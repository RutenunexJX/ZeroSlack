#include "actionregistry.h"
#include "mycodeeditor.h"
#include "filecommandcoordinator.h"
#include "shareddocument.h"
#include "tabmanager.h"
#include "uicontrols.h"
#include <QHBoxLayout>
#include <QLineEdit>
#include <QToolButton>

#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStringList>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTextStream>
#include <QVBoxLayout>
#include <QWidget>

#include <cstdio>
#include <memory>

namespace {
int checks = 0;
int failures = 0;

void expect(const char* name, bool value)
{
    ++checks;
    if (!value)
        ++failures;
    std::printf("[%s] %s\n", value ? "PASS" : "FAIL", name);
}

bool writeFixture(const QString& fileName, const QString& text)
{
    if (!QDir().mkpath(QFileInfo(fileName).absolutePath()))
        return false;
    QFile file(fileName);
    if (!file.open(QIODevice::WriteOnly
                   | QIODevice::Text
                   | QIODevice::Truncate)) {
        return false;
    }
    QTextStream(&file) << text;
    file.close();
    return true;
}

QString canonicalFixturePath(const QString& fileName)
{
    const QString canonical = QFileInfo(fileName).canonicalFilePath();
    return QDir::cleanPath(
        canonical.isEmpty()
            ? QFileInfo(fileName).absoluteFilePath()
            : canonical);
}

MyCodeEditor* editorForFile(TabManager& manager,
                            const QString& fileName)
{
    const QString expected = canonicalFixturePath(fileName);
    for (MyCodeEditor* editor : manager.openEditors()) {
        if (editor
            && canonicalFixturePath(editor->documentFileName())
                   == expected) {
            return editor;
        }
    }
    return nullptr;
}

QString tabTitleForEditor(TabManager& manager,
                          MyCodeEditor* editor)
{
    QTabWidget* group = manager.editorSplitController()
        ? manager.editorSplitController()->groupForPage(editor)
        : nullptr;
    const int index = group ? group->indexOf(editor) : -1;
    return group && index >= 0
        ? group->tabText(index)
        : QString();
}

QString fileAtTab(QTabWidget* group, int index)
{
    MyCodeEditor* editor = group
        ? qobject_cast<MyCodeEditor*>(group->widget(index))
        : nullptr;
    return editor
        ? canonicalFixturePath(editor->documentFileName())
        : QString();
}

void exerciseTabIdentityGroupingAndBatchClose()
{
    QTemporaryDir temp;
    const QString aRoot =
        temp.filePath(QStringLiteral("a_workspace"));
    const QString zRoot =
        temp.filePath(QStringLiteral("z_workspace"));
    const QString aFile =
        QDir(aRoot).filePath(QStringLiteral("a.sv"));
    const QString zFile =
        QDir(zRoot).filePath(QStringLiteral("z.sv"));
    const QString alphaTop = temp.filePath(
        QStringLiteral("alpha/common/top.sv"));
    const QString betaTop = temp.filePath(
        QStringLiteral("beta/common/top.sv"));
    const QString tailFile =
        temp.filePath(QStringLiteral("tail.sv"));
    const bool fixturesReady = temp.isValid()
        && writeFixture(
            aFile,
            QStringLiteral("module a_mod; endmodule\n"))
        && writeFixture(
            zFile,
            QStringLiteral("module z_mod; endmodule\n"))
        && writeFixture(
            alphaTop,
            QStringLiteral("module alpha_top; endmodule\n"))
        && writeFixture(
            betaTop,
            QStringLiteral("module beta_top; endmodule\n"))
        && writeFixture(
            tailFile,
            QStringLiteral("module tail_mod; endmodule\n"));
    expect("tab identity fixtures are writable", fixturesReady);
    if (!fixturesReady)
        return;

    QWidget host;
    auto* layout = new QVBoxLayout(&host);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* tabs = new QTabWidget(&host);
    layout->addWidget(tabs);
    TabManager manager(tabs);
    manager.setCrashRecoveryService(
        std::make_unique<CrashRecoveryService>(
            temp.filePath(QStringLiteral("recovery"))));
    manager.setWorkspaceScope({aRoot, zRoot}, aRoot);
    host.resize(720, 420);
    host.show();

    expect("workspace grouping fixtures open",
           manager.openFileInTab(zFile)
               && manager.openFileInTab(aFile)
               && manager.editorCount() == 2);
    QCoreApplication::processEvents();
    MyCodeEditor* aEditor = editorForFile(manager, aFile);
    MyCodeEditor* zEditor = editorForFile(manager, zFile);
    manager.setTabGroupingMode(TabGroupingMode::Module);
    QCoreApplication::processEvents();
    QTabWidget* group = aEditor
        ? manager.editorSplitController()->groupForPage(aEditor)
        : nullptr;
    expect("module grouping prefixes and sorts tabs",
           group
               && fileAtTab(group, 0)
                      == canonicalFixturePath(aFile)
               && tabTitleForEditor(manager, aEditor)
                      .startsWith(QStringLiteral("a_mod"))
               && tabTitleForEditor(manager, zEditor)
                      .startsWith(QStringLiteral("z_mod")));

    manager.setTabGroupingMode(TabGroupingMode::Workspace);
    QCoreApplication::processEvents();
    expect("workspace grouping sorts by workspace name",
           group
               && fileAtTab(group, 0)
                      == canonicalFixturePath(aFile));
    manager.setWorkspaceScope({aRoot}, aRoot);
    QCoreApplication::processEvents();
    expect("workspace scope changes regroup external tabs immediately",
           group
               && fileAtTab(group, 0)
                      == canonicalFixturePath(aFile)
               && tabTitleForEditor(manager, zEditor)
                      .startsWith(QStringLiteral("TEMP")));

    manager.setTabGroupingMode(TabGroupingMode::None);
    expect("first same-name tab initially uses only its basename",
           manager.openFileInTab(alphaTop)
               && tabTitleForEditor(
                      manager,
                      editorForFile(manager, alphaTop))
                      == QStringLiteral("TEMP  top.sv"));
    expect("opening a conflict expands both titles to shortest unique suffixes",
           manager.openFileInTab(betaTop)
               && tabTitleForEditor(
                      manager,
                      editorForFile(manager, alphaTop))
                      == QStringLiteral("TEMP  alpha/common/top.sv")
               && tabTitleForEditor(
                      manager,
                      editorForFile(manager, betaTop))
                      == QStringLiteral("TEMP  beta/common/top.sv"));

    expect("batch-close tail fixture opens",
           manager.openFileInTab(tailFile)
               && manager.editorCount() == 5);
    MyCodeEditor* alphaEditor = editorForFile(manager, alphaTop);
    MyCodeEditor* betaEditor = editorForFile(manager, betaTop);
    expect("batch-close fixture activation and lock succeed",
           alphaEditor
               && betaEditor
               && manager.activateOpenFile(alphaTop)
               && manager.setTabLocked(betaEditor, true));
    manager.closeTabsToRight();
    QCoreApplication::processEvents();
    expect("close-right removes unlocked tabs and preserves locked tabs",
           manager.editorCount() == 4
               && !editorForFile(manager, tailFile)
               && editorForFile(manager, betaTop)
               && manager.isTabLocked(betaEditor));
    manager.closeOtherTabs();
    QCoreApplication::processEvents();
    expect("close-others preserves the current and locked tabs",
           manager.editorCount() == 2
               && editorForFile(manager, alphaTop)
               && editorForFile(manager, betaTop));
    manager.setTabLocked(betaEditor, false);
    manager.closeOtherTabs();
    QCoreApplication::processEvents();
    expect("closing the last same-name conflict collapses the remaining title",
           manager.editorCount() == 1
               && tabTitleForEditor(manager, alphaEditor)
                      == QStringLiteral("TEMP  top.sv"));

    manager.setTabLocked(alphaEditor, true);
    manager.openFileInTab(tailFile);
    manager.closeAllTabs();
    QCoreApplication::processEvents();
    expect("close-all preserves locked tabs",
           manager.editorCount() == 1
               && editorForFile(manager, alphaTop)
               && manager.isTabLocked(alphaEditor));
    manager.setTabLocked(alphaEditor, false);
    manager.closeAllTabs();
    QCoreApplication::processEvents();
    expect("close-all removes every unlocked tab",
           manager.editorCount() == 0);
}
}

static void runMetadataRefreshRegression()
{
    MyCodeEditor editor;
    editor.setPlainText(QStringLiteral("module metadata;\n  logic data;\nendmodule\n"));
    DocumentModel model;
    model.registerEditor(&editor, QStringLiteral("metadata_refresh.sv"));
    const auto original = model.documentMetadataForEditor(&editor);
    editor.resetHotPathMetricsForTest();
    for (int i = 0; i < 100; ++i) {
        QTextCursor cursor(editor.document());
        cursor.movePosition(QTextCursor::End);
        cursor.insertText(QStringLiteral(" "));
        editor.setTextCursor(cursor);
        model.refreshEditorState(&editor);
    }
    const auto edited = model.documentMetadataForEditor(&editor);
    expect("metadata refresh after 100 edits never materializes text",
           editor.hotPathMetricsForTest().fullTextMaterializations == 0
               && edited.text.isEmpty());
    expect("metadata refresh preserves dirty state, revision and cursor",
           edited.dirty && !edited.saved
               && edited.textVersion == original.textVersion + 100
               && edited.savedTextVersion == original.savedTextVersion
               && edited.cursorPosition == editor.textCursor().position()
               && edited.cursorLine == editor.textCursor().blockNumber() + 1);
    const auto full = model.documentForEditor(&editor);
    expect("explicit full snapshot still materializes current body",
           full.text == editor.QPlainTextEdit::toPlainText()
               && editor.hotPathMetricsForTest().fullTextMaterializations == 1);
    editor.setDocumentFileName(QStringLiteral("metadata_renamed.sv"));
    const auto renamed = model.documentMetadataForEditor(&editor);
    expect("filename signal refresh preserves identity and revision",
           renamed.fileName.endsWith(QStringLiteral("metadata_renamed.sv"))
               && renamed.textVersion == edited.textVersion
               && model.editorForFile(renamed.fileName) == &editor
               && !model.editorForFile(original.fileName));
    model.markSaved(&editor);
    model.refreshEditorState(&editor);
    const auto saved = model.documentMetadataForEditor(&editor);
    expect("metadata retains saved revision after explicit save",
           saved.saved && !saved.dirty && saved.text.isEmpty()
               && saved.savedTextVersion == edited.textVersion);
}

void runRecoveryQueueRegression()
{
    QTemporaryDir source;
    QTemporaryDir storage;
    const QString path = source.filePath("queued.sv");
    expect("queued recovery fixture", writeFixture(path, "module queued; endmodule\n"));
    QTabWidget widget;
    TabManager manager(&widget);
    manager.setCrashRecoveryService(std::make_unique<CrashRecoveryService>(storage.path()));
    manager.setWorkspaceScope({source.path()}, source.path());
    expect("queued recovery document opens", manager.openFileInTab(path));
    auto* editor = manager.getCurrentEditor();
    auto* document = manager.sharedDocumentForEditor(editor);
    auto edit = [&](const QString& text) {
        QTextCursor cursor(document->textDocument());
        cursor.movePosition(QTextCursor::End);
        cursor.insertText(text);
    };
    edit("// first dirty revision\n");
    for (int i = 0; i < 40; ++i) manager.checkpointCrashRecovery();
    manager.flushCrashRecovery();
    auto metrics = manager.crashRecoveryMetricsForTesting();
    expect("same revision forced checkpoints capture and commit once",
        metrics.value("captures").toUInt() == 1 && metrics.value("committed").toUInt() == 1);
    const auto started = metrics.value("started").toUInt();
    for (int i = 0; i < 100; ++i) {
        edit(QStringLiteral("// rapid %1\n").arg(i));
        manager.checkpointCrashRecovery();
    }
    manager.flushCrashRecovery();
    metrics = manager.crashRecoveryMetricsForTesting();
    auto candidates = manager.listCrashRecoveryCandidates(source.path()).candidates;
    expect("rapid edits merge into one pending revision and persist the newest text",
        metrics.value("started").toUInt() - started <= 2
        && metrics.value("maximumPending").toUInt() == 1
        && candidates.size() == 1 && candidates.first().documentRevision == document->textRevision()
        && manager.recoverCrashRecoveryText(candidates.first().recoveryId, source.path()).text
            == document->textDocument()->toPlainText());
    edit(QString(1000000, QLatin1Char(' ')));
    manager.checkpointCrashRecovery();
    expect("normal save succeeds with recovery work active", manager.saveCurrentTab());
    manager.flushCrashRecovery();
    expect("saved document cannot be resurrected by an old recovery write",
        manager.listCrashRecoveryCandidates(source.path()).candidates.isEmpty());
    edit("// before discard\n");
    manager.flushCrashRecovery();
    candidates = manager.listCrashRecoveryCandidates(source.path()).candidates;
    expect("discard fixture has a persisted record", candidates.size() == 1);
    if (!candidates.isEmpty()) {
        edit("// pending during discard\n");
        manager.checkpointCrashRecovery();
        expect("discard cancels captured generations", manager.discardCrashRecoveryCandidate(candidates.first().recoveryId, source.path()).succeeded());
        manager.checkpointCrashRecovery();
        manager.flushCrashRecovery();
        expect("discarded revision stays absent across checkpoints", manager.listCrashRecoveryCandidates(source.path()).candidates.isEmpty());
    }
    edit("// new edit after discard\n");
    manager.flushCrashRecovery();
    expect("a new edit may create a fresh recovery record", manager.listCrashRecoveryCandidates(source.path()).candidates.size() == 1);
    edit("// closing\n");
    manager.checkpointCrashRecovery();
    manager.clearCrashRecoveryAfterNormalClose();
    manager.checkpointCrashRecovery();
    manager.flushCrashRecovery();
    expect("normal close cancels pending writes and suppresses later checkpoints",
        manager.listCrashRecoveryCandidates(source.path()).candidates.isEmpty());

    const QString blocked = storage.filePath("blocked");
    expect("recovery fault fixture blocks its storage root", writeFixture(blocked, "blocked"));
    manager.setCrashRecoveryService(std::make_unique<CrashRecoveryService>(blocked));
    QSignalSpy failuresSpy(&manager, &TabManager::crashRecoveryOperationFailed);
    manager.flushCrashRecovery();
    metrics = manager.crashRecoveryMetricsForTesting();
    expect("storage failures are visible with one bounded retry",
        failuresSpy.size() == 2 && metrics.value("started").toUInt() == 2 && metrics.value("retries").toUInt() == 1);
    expect("fault storage can be repaired", QFile::remove(blocked) && QDir().mkpath(blocked));
    manager.checkpointCrashRecovery();
    manager.flushCrashRecovery();
    expect("same revision retries after explicit checkpoint and storage repair",
        manager.listCrashRecoveryCandidates(source.path()).candidates.size() == 1);
    const auto oldWorkspaceCandidate = manager.listCrashRecoveryCandidates(source.path()).candidates.value(0);
    manager.setWorkspaceScope({}, {});
    manager.checkpointCrashRecovery();
    expect("discarding an old workspace candidate preserves a distinct pending recovery key",
        manager.discardCrashRecoveryCandidate(oldWorkspaceCandidate.recoveryId, source.path()).succeeded());
    manager.flushCrashRecovery();
    expect("workspace ownership migration removes the old recovery key after replacement succeeds",
        manager.listCrashRecoveryCandidates(source.path()).candidates.isEmpty()
        && manager.listCrashRecoveryCandidates().candidates.size() == 1);
    manager.clearCrashRecoveryAfterNormalClose();

    {
        QTabWidget exitWidget;
        TabManager exiting(&exitWidget);
        exiting.setCrashRecoveryService(std::make_unique<CrashRecoveryService>(storage.path()));
        exiting.setWorkspaceScope({source.path()}, source.path());
        exiting.openFileInTab(path);
        exiting.getCurrentEditor()->insertPlainText("// retained on abnormal shutdown\n");
    }
    CrashRecoveryService restarted(storage.path());
    expect("destruction without normal-close acceptance drains the newest dirty snapshot",
        restarted.listCandidates(source.path()).candidates.size() == 1);
}

void runLongPathRecoveryRegression()
{
    QTemporaryDir fixture;
    expect("long recovery integration fixture", fixture.isValid());
    if (!fixture.isValid()) return;
    const QString workspace = fixture.filePath("workspace");
    const QString source = workspace + "/unit.sv";
    const QString root = fixture.filePath(QString(100, 'r'));
    const QString baseline = "module base; endmodule\n";
    expect("long recovery integration source", writeFixture(source, baseline));
    QTabWidget tabs;
    TabManager manager(&tabs);
    manager.setCrashRecoveryService(std::make_unique<CrashRecoveryService>(root));
    manager.setWorkspaceScope({workspace}, workspace);
    expect("long recovery integration opens", manager.openFileInTab(source));
    auto* document = manager.sharedDocumentForEditor(manager.getCurrentEditor());
    if (!document) return;
    const auto edit = [&] (const QString& text) {
        QTextCursor cursor(document->textDocument());cursor.movePosition(QTextCursor::End);cursor.insertText(text);
    };
    edit("// first recovery generation\n");
    manager.flushCrashRecovery();
    auto listed = manager.listCrashRecoveryCandidates(workspace);
    expect("long recovery integration persists exactly one candidate", listed.succeeded() && listed.candidates.size() == 1);
    if (listed.candidates.size() != 1) return;
    const auto original = listed.candidates.first();
    const QString claim = original.storagePath + ".claim";
    expect("long integration exercises a claim beyond MAX_PATH", claim.size() > 260);
    std::printf("LONG_RECOVERY_CLAIM length=%lld path=%s\n", static_cast<long long>(claim.size()), qPrintable(claim));
    expect("long integration initial claim", manager.recoverCrashRecoveryText(original.recoveryId, workspace).succeeded());
    expect("long integration normal save", manager.saveCurrentTab());
    manager.flushCrashRecovery();
    expect("long integration save releases the prior claim", !QFileInfo::exists(claim));
    edit("// before discard\n");
    manager.flushCrashRecovery();
    listed = manager.listCrashRecoveryCandidates(workspace);
    expect("long integration discard fixture", listed.candidates.size() == 1);
    if (listed.candidates.size() != 1) return;
    const auto beforeDiscard = listed.candidates.first();
    edit("// captured while discarding\n");
    const auto discardedRevision = document->textRevision();
    manager.checkpointCrashRecovery();
    const auto discarded = manager.discardCrashRecoveryCandidate(beforeDiscard.recoveryId, workspace);
    expect("long integration discard succeeds", discarded.succeeded());
    manager.checkpointCrashRecovery();manager.flushCrashRecovery();
    expect("long integration discard cancels old captured generations", manager.listCrashRecoveryCandidates(workspace).candidates.isEmpty()
           && !QFileInfo::exists(beforeDiscard.storagePath) && !QFileInfo::exists(beforeDiscard.storagePath + ".claim")
           && document->textRevision() == discardedRevision && document->dirty());
    edit("// recovery after discard\n");manager.flushCrashRecovery();
    listed = manager.listCrashRecoveryCandidates(workspace);
    expect("long integration new edit persists", listed.candidates.size() == 1);
    if (listed.candidates.size() != 1) return;
    const auto reviewed = manager.compareCrashRecoveryCandidate(listed.candidates.first().recoveryId, workspace);
    const auto recovered = manager.recoverCrashRecoveryText(listed.candidates.first().recoveryId, workspace);
    expect("long integration review and claim preserve current text", reviewed.succeeded() && recovered.succeeded()
           && recovered.text == document->textDocument()->toPlainText());
    manager.setCrashRecoveryService(std::make_unique<CrashRecoveryService>(fixture.filePath("continuing")));
    expect("long integration old owner releases claim", !QFileInfo::exists(reviewed.candidate.storagePath + ".claim"));
    QTabWidget restoredTabs;TabManager restored(&restoredTabs);
    restored.setCrashRecoveryService(std::make_unique<CrashRecoveryService>(root));restored.setWorkspaceScope({workspace},workspace);
    const auto applied = restored.applyCrashRecoveryCandidate(reviewed.candidate);
    auto* editor = restored.getCurrentEditor();auto* restoredDocument = restored.sharedDocumentForEditor(editor);
    expect("long integration apply restores dirty revision", applied.succeeded() && applied.openedView && restoredDocument
           && restoredDocument->dirty() && restoredDocument->textRevision() == applied.documentRevision
           && restoredDocument->textRevision() >= reviewed.candidate.documentRevision && restored.hasUnsavedChanges());
    expect("long integration apply synchronizes text and editor cache", restoredDocument && editor
           && restoredDocument->textDocument()->toPlainText() == recovered.text
           && restored.getPlainTextFromOpenFile(source) == recovered.text && editor->cachedDocumentText() == recovered.text
           && editor->semanticDocumentRevision() == restoredDocument->textRevision());
    QFile unchanged(source);const bool readable=unchanged.open(QIODevice::ReadOnly);
    expect("long integration recovery never overwrites source", readable
           && !QString::fromUtf8(unchanged.readAll()).contains("recovery after discard"));
    restored.clearCrashRecoveryAfterNormalClose();manager.clearCrashRecoveryAfterNormalClose();
}

void runUnifiedRegionDocuments()
{
    QTemporaryDir temporary;
    const auto path=temporary.filePath(QStringLiteral("regions.sv"));
    expect("region fixture created",writeFixture(path,QStringLiteral("module regions;\nendmodule\n")));
    QWidget window;
    auto* outer=new QVBoxLayout(&window);
    auto* toolbar=UiControls::toolButton(&window); toolbar->setText(QStringLiteral("Toolbar")); outer->addWidget(toolbar);
    auto* row=new QHBoxLayout; outer->addLayout(row);
    auto* mainHost=new QWidget(&window); row->addWidget(mainHost);
    auto* tabs=UiControls::editorTabWidget(mainHost);
    TabManager manager(tabs);
    manager.enableSplitLayout(mainHost);
    manager.setWorkspaceScope({temporary.path()},temporary.path());
    manager.setCrashRecoveryService(std::make_unique<CrashRecoveryService>(temporary.filePath(QStringLiteral("recovery"))));
    auto* registry=manager.editorSplitController();
    for (const auto& id : {QStringLiteral("left"),QStringLiteral("right"),QStringLiteral("bottom")}) {
        auto* host=new QWidget(&window); row->addWidget(host); registry->registerRegion(id,host);
    }
    expect("document opens once for the region fixture",manager.openFileInTab(path));
    auto* first=manager.getCurrentEditor(); auto* document=manager.sharedDocumentForEditor(first);
    expect("duplicate view uses existing document",manager.duplicateCurrentView());
    auto* second=manager.getCurrentEditor();
    expect("second view has an independent identity",second!=first && manager.sharedDocumentForEditor(second)==document);
    registry->movePage(second,registry->regionGroup(QStringLiteral("left")));
    auto* tool=new QLineEdit;
    auto* right=registry->regionGroup(QStringLiteral("right"));
    right->addTab(tool,QStringLiteral("Tool"));
    registry->registerPage(tool,QStringLiteral("tool:focus"),QStringLiteral("tool"),[=] { return registry->parkPage(tool); });
    window.resize(1200,700); window.show(); window.activateWindow(); QApplication::processEvents();
    registry->activatePage(first);
    const auto pageId=registry->pageId(first);
    const auto documentId=document->documentId();
    auto firstCursor=first->textCursor(); firstCursor.setPosition(4); first->setTextCursor(firstCursor);
    auto secondCursor=second->textCursor(); secondCursor.setPosition(0); second->setTextCursor(secondCursor);
    for (const auto& id : {QStringLiteral("bottom"),QStringLiteral("right"),QStringLiteral("left"),QStringLiteral("main")})
        expect("code view moves without reloading document",registry->movePage(first,registry->regionGroup(id))
            && registry->pageId(first)==pageId && document->documentId()==documentId && document->viewCount()==2
            && manager.openEditors().contains(first) && manager.openEditors().contains(second));
    first->insertPlainText(QStringLiteral("_changed"));
    expect("cross-region edit shares content",first->toPlainText()==second->toPlainText() && document->dirty());
    second->undo();
    expect("cross-region undo uses one history",first->toPlainText()==QStringLiteral("module regions;\nendmodule\n") && second->toPlainText()==first->toPlainText());
    first->redo();
    expect("cross-region redo uses one history",document->dirty() && first->toPlainText()==second->toPlainText());
    registry->activatePage(second); second->setFocus(); QApplication::processEvents();
    expect("focused sidebar is the command target",manager.editorActionTarget()==second);
    toolbar->setFocus(); QApplication::processEvents();
    expect("toolbar focus retains last document target",manager.editorActionTarget()==second);
    registry->activatePage(tool); tool->setFocus(); QApplication::processEvents();
    expect("tool page clears background code command target",manager.editorActionTarget()==nullptr);
    expect("tool focus retains the explicit document context without copying text",
           manager.contextEditor()==second && manager.contextDocumentMetadata().documentId==documentId
           && manager.contextDocumentMetadata().fileName==path && manager.contextDocumentMetadata().text.isEmpty());
    expect("unknown view identity cannot use a background document",manager.editorActionTarget(QStringLiteral("missing"))==nullptr);
    registry->activatePage(first); manager.flushCrashRecovery();
    const int candidates=manager.listCrashRecoveryCandidates(temporary.path()).candidates.size();
    manager.closeTab(registry->groupForPage(first)->indexOf(first));
    manager.flushCrashRecovery();
    expect("closing one regional view keeps the dirty document and recovery",document->viewCount()==1 && document->dirty()
        && manager.openEditors().contains(second) && candidates==1
        && manager.listCrashRecoveryCandidates(temporary.path()).candidates.size()==1);
    expect("remaining sidebar view saves the shared document",manager.saveEditorView(second,false,path) && !document->dirty());
    expect("clean final regional view closes",manager.closeAllTabs() && manager.editorCount()==0);
    expect("closing the final code view clears its context even when a tool remains",
           !manager.contextPage() && manager.contextDocumentMetadata().documentId.isEmpty());
}

static void exerciseFoldedViewSnapshot()
{
    QTemporaryDir fixture;
    const QString path = fixture.filePath("folded.sv");
    QString source = QStringLiteral("module folded;\n");
    for (int i = 0; i < 3; ++i)
        source += QStringLiteral("initial begin : part%1\n  logic v;\nend\n").arg(i);
    source += QStringLiteral("endmodule\n");
    for (int i = 0; i < 70; ++i)
        source += QStringLiteral("// row %1\n").arg(i);
    SharedDocument shared(path, path, source);
    QWidget host;
    QHBoxLayout row(&host);
    MyCodeEditor left, right;
    row.addWidget(&left);
    row.addWidget(&right);
    host.resize(740, 280);
    host.show();
    shared.attachView(&left);
    shared.attachView(&right);
    QCoreApplication::processEvents();
    expect("split views fold independently in a different order",
           left.toggleFoldAtLineForTest(7) && left.toggleFoldAtLineForTest(1)
           && right.toggleFoldAtLineForTest(4));
    QTextCursor selection(left.document()->findBlockByNumber(42));
    selection.movePosition(QTextCursor::EndOfBlock);
    selection.movePosition(QTextCursor::PreviousCharacter, QTextCursor::KeepAnchor, 2);
    left.setTextCursor(selection);
    right.setTextCursor(QTextCursor(right.document()->findBlockByNumber(35)));
    left.viewProjectionActive();
    right.viewProjectionActive();
    left.verticalScrollBar()->setValue(11);
    right.verticalScrollBar()->setValue(17);
    const auto saved = shared.viewState(&left);
    const auto peer = shared.viewState(&right);
    expect("snapshot reads the latest reverse selection, scroll and ordered folds",
           saved.cursorPosition == selection.position() && saved.anchorPosition == selection.anchor()
           && saved.verticalScrollValue == 11 && peer.verticalScrollValue == 17
           && saved.folding.collapsedRanges.size() == 2
           && saved.folding.collapsedRanges.at(0).fallbackStartLine == 1
           && saved.folding.collapsedRanges.at(1).fallbackStartLine == 7
           && peer.folding.collapsedRanges.size() == 1
           && peer.folding.collapsedRanges.first().fallbackStartLine == 4);
    expect("detach reads the current view without changing its peer",
           shared.detachView(&left) && left.document() != right.document()
           && left.textCursor().position() == saved.cursorPosition
           && left.textCursor().anchor() == saved.anchorPosition
           && left.foldCollapsedAtLineForTest(1) && left.foldCollapsedAtLineForTest(7)
           && left.verticalScrollBar()->value() == saved.verticalScrollValue
           && right.textCursor().position() == peer.cursorPosition
           && right.verticalScrollBar()->value() == peer.verticalScrollValue);
    expect("reopening the first view restores its identity and independent folds",
           shared.attachView(&left, saved) == saved.viewId && left.document() == right.document()
           && left.foldCollapsedAtLineForTest(1) && !left.foldCollapsedAtLineForTest(4)
           && left.foldCollapsedAtLineForTest(7) && right.foldCollapsedAtLineForTest(4)
           && left.textCursor().position() == saved.cursorPosition
           && left.textCursor().anchor() == saved.anchorPosition
           && left.verticalScrollBar()->value() == saved.verticalScrollValue);
}

int main(int argc, char** argv)
{
    QApplication application(argc, argv);
    exerciseFoldedViewSnapshot();
    runMetadataRefreshRegression();
    runRecoveryQueueRegression();

    SharedDocumentRegistry registry;
    const QString fileName =
        QStringLiteral("shared_document_fixture.sv");
    const QString initialText = QStringLiteral(
        "module shared;\n"
        "  logic data; // %1\n"
        "endmodule\n")
        .arg(QString(240, QLatin1Char('x')));
    SharedDocument* document =
        registry.acquire(fileName, initialText);
    expect("registry creates one canonical document",
           document
               && registry.acquire(fileName,
                                   QStringLiteral("ignored"))
                      == document
               && registry.documents().size() == 1);

    MyCodeEditor left;
    MyCodeEditor right;
    SharedDocumentViewState leftState;
    leftState.cursorPosition = 0;
    leftState.anchorPosition = 0;
    SharedDocumentViewState rightState;
    rightState.cursorPosition = initialText.indexOf(
        QStringLiteral("data"));
    rightState.anchorPosition = rightState.cursorPosition;
    const QString leftViewId =
        document->attachView(&left, leftState);
    // A duplicated/restored view state can carry the source view identity.
    // The canonical Document must regenerate that collision centrally.
    rightState.viewId = leftViewId;
    const QString rightViewId =
        document->attachView(&right, rightState);

    expect("two views bind the same QTextDocument",
           !leftViewId.isEmpty()
               && !rightViewId.isEmpty()
               && leftViewId != rightViewId
               && left.document() == right.document()
               && left.document() == document->textDocument()
               && document->viewCount() == 2);
    expect("duplicate restored view identity is regenerated",
           !leftViewId.isEmpty()
               && !rightViewId.isEmpty()
               && leftViewId != rightViewId
               && document->viewState(&left).viewId
                      == leftViewId
               && document->viewState(&right).viewId
                      == rightViewId);
    expect("view cursors remain independent",
           left.textCursor().position() == 0
               && right.textCursor().position()
                      == rightState.cursorPosition);

    QSignalSpy revisionSpy(
        document,
        &SharedDocument::textRevisionChanged);
    QTextCursor insertion(left.document());
    insertion.setPosition(initialText.indexOf(
        QStringLiteral("data")));
    insertion.insertText(QStringLiteral("next_"));
    QCoreApplication::processEvents();
    const QString editedText =
        QString(initialText).insert(
            initialText.indexOf(QStringLiteral("data")),
            QStringLiteral("next_"));
    expect("one edit is visible in every view",
           left.toPlainText() == editedText
               && right.toPlainText() == editedText);
    expect("shared document owns one dirty and revision state",
           document->dirty()
               && document->textRevision() == 1
               && left.semanticDocumentRevision() == 1
               && right.semanticDocumentRevision() == 1
               && revisionSpy.size() == 1);

    right.undo();
    QCoreApplication::processEvents();
    expect("undo from either view reverts the shared stack",
           left.toPlainText() == initialText
               && right.toPlainText() == initialText
               && !document->dirty());
    left.redo();
    QCoreApplication::processEvents();
    expect("redo from either view advances the shared stack",
           left.toPlainText() == editedText
               && right.toPlainText() == editedText
               && document->dirty());
    document->markSaved();
    expect("markSaved updates the sole document state",
           !document->dirty()
               && document->savedTextRevision()
                      == document->textRevision());

    QTextCursor leftSelection(left.document());
    leftSelection.setPosition(0);
    leftSelection.setPosition(6, QTextCursor::KeepAnchor);
    left.setTextCursor(leftSelection);
    QTextCursor rightCursor(right.document());
    rightCursor.setPosition(
        qMax(0, right.document()->characterCount() - 1));
    right.setTextCursor(rightCursor);
    expect("selection belongs to the view, not the document",
           document->viewState(&left).anchorPosition == 0
               && document->viewState(&left).cursorPosition == 6
               && document->viewState(&right).cursorPosition
                      != document->viewState(&left).cursorPosition);

    document->setReadOnly(true);
    document->setExternalState(
        SharedDocumentExternalState::Conflict);
    expect("document status is shared across all views",
           left.isReadOnly()
               && right.isReadOnly()
               && document->externalState()
                      == SharedDocumentExternalState::Conflict);
    document->setReadOnly(false);

    expect("detaching preserves a safe independent document",
           document->detachView(&left)
               && left.document() != right.document()
               && left.textCursor().document()
                      == left.document()
               && left.toPlainText() == right.toPlainText()
               && document->viewCount() == 1);
    QTextCursor rightEdit(right.document());
    rightEdit.movePosition(QTextCursor::End);
    rightEdit.insertText(QStringLiteral("// right only\n"));
    QCoreApplication::processEvents();
    expect("detached view no longer observes shared edits",
           !right.toPlainText().endsWith(
               left.toPlainText())
               && !left.toPlainText().contains(
                   QStringLiteral("right only")));

    expect("registry refuses to release an attached document",
           !registry.releaseIfUnused(document));
    expect("last view can detach before registry release",
           document->detachView(&right)
               && document->viewCount() == 0);
    expect("unused document is released atomically",
           registry.releaseIfUnused(document)
               && registry.documents().isEmpty());

    QTemporaryDir temp;
    const QString managedFile =
        temp.filePath(QStringLiteral("shared_tabs.sv"));
    QFile managedFixture(managedFile);
    bool wroteFixture =
        managedFixture.open(
            QIODevice::WriteOnly
            | QIODevice::Text
            | QIODevice::Truncate);
    if (wroteFixture) {
        QTextStream(&managedFixture) << initialText;
        managedFixture.close();
    }
    expect("tab manager fixture is writable",
           temp.isValid() && wroteFixture);

    QWidget splitHost;
    auto* splitLayout = new QVBoxLayout(&splitHost);
    splitLayout->setContentsMargins(0, 0, 0, 0);
    auto* initialTabs = new QTabWidget(&splitHost);
    splitLayout->addWidget(initialTabs);
    TabManager manager(initialTabs);
    expect("tab grouping stable ids round-trip and reject unknown values",
           tabGroupingModeFromStableId(
               tabGroupingModeStableId(TabGroupingMode::None))
                   == TabGroupingMode::None
               && tabGroupingModeFromStableId(
                      tabGroupingModeStableId(TabGroupingMode::Module))
                      == TabGroupingMode::Module
               && tabGroupingModeFromStableId(
                      tabGroupingModeStableId(TabGroupingMode::Workspace))
                      == TabGroupingMode::Workspace
               && tabGroupingModeFromStableId(
                      QStringLiteral("future-mode"))
                      == TabGroupingMode::None);
    QTemporaryDir recoveryStorage;
    expect("recovery storage fixture is writable",
           recoveryStorage.isValid());
    manager.setCrashRecoveryService(
        std::make_unique<CrashRecoveryService>(
            recoveryStorage.path()));
    manager.setWorkspaceScope(
        {temp.path()},
        temp.path());
    manager.enableSplitLayout(&splitHost);
    splitHost.resize(900, 620);
    splitHost.show();
    expect("tab manager opens canonical file",
           manager.openFileInTab(managedFile)
               && manager.editorCount() == 1);
    MyCodeEditor* firstView = manager.getCurrentEditor();
    expect("right split creates a second shared view",
           manager.splitCurrentView(
               EditorSplitDirection::Right)
               && manager.splitCount() == 2
               && manager.editorCount() == 2);
    MyCodeEditor* secondView = manager.getCurrentEditor();
    SharedDocument* managedDocument =
        manager.sharedDocumentForEditor(firstView);
    expect("TabManager views share document dirty and undo state",
           firstView
               && secondView
               && firstView != secondView
               && managedDocument
               && managedDocument
                      == manager.sharedDocumentForEditor(secondView)
               && firstView->document() == secondView->document()
               && managedDocument->viewCount() == 2);

    QStringList requestedTabActionIds;
    manager.setRegisteredTabActionRequestHandler(
        [&manager, &requestedTabActionIds](
            const QString& actionId,
            QString* failureReason) {
            requestedTabActionIds.append(actionId);
            return manager.executeRegisteredTabAction(
                actionId, failureReason);
        });
    QTabWidget* firstGroup =
        manager.editorSplitController()
            ->groupForPage(firstView);
    const int firstIndex = firstGroup
        ? firstGroup->indexOf(firstView)
        : -1;
    QString tabActionFailure =
        QStringLiteral("stale failure");
    const int viewsBeforeDuplicate =
        manager.editorCount();
    const QString duplicateActionId =
        QString::fromLatin1(
            ActionIds::ViewEditorTabDuplicate);
    const bool duplicateRequested =
        manager.requestTabAction(
            duplicateActionId,
            firstGroup,
            firstIndex,
            &tabActionFailure);
    MyCodeEditor* duplicatedView =
        manager.getCurrentEditor();
    expect("Tab context duplicate uses the canonical registered Action",
           duplicateRequested
               && requestedTabActionIds.value(0)
                      == duplicateActionId
               && tabActionFailure.isEmpty()
               && duplicatedView
               && duplicatedView != firstView
               && duplicatedView != secondView
               && manager.editorCount()
                      == viewsBeforeDuplicate + 1
               && managedDocument->viewCount() == 3
               && manager.sharedDocumentForEditor(
                      duplicatedView)
                      == managedDocument
               && duplicatedView->document()
                      == firstView->document());

    const QString toggleLockActionId =
        QString::fromLatin1(
            ActionIds::ViewEditorTabToggleLocked);
    tabActionFailure = QStringLiteral("stale failure");
    expect("Tab context lock targets the clicked shared-document view",
           manager.requestTabAction(
               toggleLockActionId,
               firstGroup,
               firstIndex,
               &tabActionFailure)
               && requestedTabActionIds.value(1)
                      == toggleLockActionId
               && tabActionFailure.isEmpty()
               && manager.getCurrentEditor() == firstView
               && manager.isTabLocked(firstView)
               && firstView->property(
                      "editorTabLocked").toBool()
               && !manager.isTabLocked(secondView));
    expect("Tab context unlock uses the same registered Action route",
           manager.requestTabAction(
               toggleLockActionId,
               firstGroup,
               firstIndex,
               &tabActionFailure)
               && requestedTabActionIds.value(2)
                      == toggleLockActionId
               && tabActionFailure.isEmpty()
               && !manager.isTabLocked(firstView)
               && !firstView->property(
                       "editorTabLocked").toBool());

    QTabWidget* duplicatedGroup =
        manager.editorSplitController()
            ->groupForPage(duplicatedView);
    const int duplicatedIndex = duplicatedGroup
        ? duplicatedGroup->indexOf(duplicatedView)
        : -1;
    const QString closeActionId =
        QString::fromLatin1(
            ActionIds::ViewEditorTabClose);
    tabActionFailure = QStringLiteral("stale failure");
    expect("Tab context close returns to the original shared-view set",
           manager.requestTabAction(
               closeActionId,
               duplicatedGroup,
               duplicatedIndex,
               &tabActionFailure)
               && requestedTabActionIds.value(3)
                      == closeActionId
               && tabActionFailure.isEmpty()
               && manager.editorCount()
                      == viewsBeforeDuplicate
               && managedDocument->viewCount() == 2);
    // Restore the pre-fixture active split so subsequent index-based close
    // checks continue to target the original second view.
    QTabWidget* secondGroup =
        manager.editorSplitController()
            ->groupForPage(secondView);
    if (secondGroup) {
        manager.editorSplitController()
            ->setActiveGroup(secondGroup);
        secondGroup->setCurrentWidget(secondView);
    }

    QSignalSpy sessionStateSpy(
        &manager,
        &TabManager::workspaceSessionStateChanged);
    const int sessionChangesBeforeLock = sessionStateSpy.size();
    expect("tab lock transition schedules one workspace session update",
           manager.setTabLocked(firstView, true)
               && sessionStateSpy.size()
                      == sessionChangesBeforeLock + 1);
    expect("repeating the same tab lock state is persistence-idempotent",
           manager.setTabLocked(firstView, true)
               && sessionStateSpy.size()
                      == sessionChangesBeforeLock + 1);
    expect("tab unlock transition schedules one workspace session update",
           manager.setTabLocked(firstView, false)
               && sessionStateSpy.size()
                      == sessionChangesBeforeLock + 2);
    const int sessionChangesBeforeGrouping = sessionStateSpy.size();
    manager.setTabGroupingMode(TabGroupingMode::Module);
    const int sessionChangesAfterGrouping = sessionStateSpy.size();
    manager.setTabGroupingMode(TabGroupingMode::Module);
    expect("tab grouping schedules once and identical mode is idempotent",
           sessionChangesAfterGrouping
                   == sessionChangesBeforeGrouping + 1
               && sessionStateSpy.size()
                      == sessionChangesAfterGrouping);
    manager.setTabGroupingMode(TabGroupingMode::None);

    QSignalSpy managerEditedSpy(
        manager.getDocumentModel(),
        &DocumentModel::documentEdited);
    firstView->resetHotPathMetricsForTest();
    secondView->resetHotPathMetricsForTest();
    QTextCursor managedEdit(firstView->document());
    managedEdit.setPosition(
        initialText.indexOf(QStringLiteral("data")));
    managedEdit.insertText(QStringLiteral("shared_"));
    expect("shared tab metadata updates do not materialize either view",
           firstView->hotPathMetricsForTest().fullTextMaterializations == 0
               && secondView->hotPathMetricsForTest().fullTextMaterializations == 0);
    QCoreApplication::processEvents();
    expect("one shared edit publishes one DocumentModel edit",
           managerEditedSpy.size() == 1
               && firstView->toPlainText()
                      == secondView->toPlainText()
               && manager.hasUnsavedChanges());
    expect("dirty marker is visible in every view tab",
           manager.editorSplitController()
                       ->groupForPage(firstView)
                       ->tabText(
                           manager.editorSplitController()
                               ->groupForPage(firstView)
                               ->indexOf(firstView))
                       .contains(QStringLiteral("●"))
               && manager.editorSplitController()
                      ->groupForPage(secondView)
                      ->tabText(
                          manager.editorSplitController()
                              ->groupForPage(secondView)
                              ->indexOf(secondView))
                      .contains(QStringLiteral("●")));

    secondView->undo();
    QCoreApplication::processEvents();
    expect("undo in split view restores both panes",
           firstView->toPlainText() == initialText
               && secondView->toPlainText() == initialText
               && !managedDocument->dirty());
    firstView->redo();
    QCoreApplication::processEvents();
    managedDocument->markSaved();
    manager.getDocumentModel()->markSaved(firstView);

    managedDocument->setExternalState(
        SharedDocumentExternalState::Conflict);
    QCoreApplication::processEvents();
    expect("conflict marker and full-path tooltip are shared",
           manager.editorSplitController()
                       ->groupForPage(firstView)
                       ->tabText(
                           manager.editorSplitController()
                               ->groupForPage(firstView)
                               ->indexOf(firstView))
                       .contains(QStringLiteral("⚠"))
               && manager.editorSplitController()
                      ->groupForPage(secondView)
                      ->tabToolTip(
                          manager.editorSplitController()
                              ->groupForPage(secondView)
                              ->indexOf(secondView))
                      .contains(
                          QDir::toNativeSeparators(managedFile)));
    managedDocument->setExternalState(
        SharedDocumentExternalState::Current);

    const QString reassignedFile =
        temp.filePath(
            QStringLiteral(
                "shared_tabs_reassigned.sv"));
    QFile reassignedFixture(reassignedFile);
    if (reassignedFixture.open(
            QIODevice::WriteOnly
            | QIODevice::Text
            | QIODevice::Truncate)) {
        QTextStream(&reassignedFixture)
            << initialText;
        reassignedFixture.close();
    }
    manager.getDocumentModel()
        ->setDocumentFileName(
            firstView,
            reassignedFile);
    expect("DocumentModel identity change updates the shared document",
           managedDocument->fileName()
                   == QDir::cleanPath(
                       QFileInfo(
                           reassignedFile)
                           .absoluteFilePath())
               && QFileInfo(
                      reassignedFile)
                      .isFile()
               && firstView
                      ->documentFileName()
                      == secondView
                             ->documentFileName()
               && manager
                      .sharedDocumentForEditor(
                          secondView)
                      == managedDocument);

    manager.editorSplitController()->activatePage(secondView);
    expect("locked close targets the explicitly activated view",manager.getCurrentEditor()==secondView);
    manager.setTabLocked(secondView, true);
    const int lockedCount = manager.editorCount();
    manager.closeTab(
        manager.editorSplitController()
            ->groupForPage(secondView)
            ->indexOf(secondView));
    expect("locked tab rejects close",
           manager.editorCount() == lockedCount
               && manager.isTabLocked(secondView));
    manager.setTabLocked(secondView, false);
    manager.closeTab(
        manager.editorSplitController()
            ->groupForPage(secondView)
            ->indexOf(secondView));
    QCoreApplication::processEvents();
    expect("closing one view keeps the canonical document",
           manager.editorCount() == 1
               && managedDocument->viewCount() == 1);
    expect("recently closed view reopens into the same document",
           manager.reopenClosedTab()
               && manager.editorCount() == 2
               && managedDocument->viewCount() == 2
               && manager.sharedDocumentForEditor(
                      manager.getCurrentEditor())
                      == managedDocument);

    const QList<MyCodeEditor*> sessionViews =
        manager.openEditors();
    QHash<QString, int> expectedHorizontalScroll;
    for (int index = 0; index < sessionViews.size(); ++index) {
        MyCodeEditor* editor = sessionViews.at(index);
        editor->setLineWrapMode(QPlainTextEdit::NoWrap);
        expectedHorizontalScroll.insert(
            editor->property("editorViewId").toString(),
            index == 0 ? 29 : 73);
    }
    QCoreApplication::processEvents();
    bool horizontalRangesAvailable = sessionViews.size() == 2;
    const int sessionChangesBeforeHorizontalScroll =
        sessionStateSpy.size();
    for (MyCodeEditor* editor : sessionViews) {
        const int requested = expectedHorizontalScroll.value(
            editor->property("editorViewId").toString());
        QScrollBar* bar = editor->horizontalScrollBar();
        horizontalRangesAvailable = horizontalRangesAvailable
            && bar && bar->maximum() >= requested;
        if (bar)
            bar->setValue(requested);
    }
    expect("split views expose independent horizontal scroll ranges",
           horizontalRangesAvailable
               && sessionStateSpy.size()
                      > sessionChangesBeforeHorizontalScroll);

    const QList<WorkspaceSessionTabState> splitSession =
        manager.workspaceSessionTabs(temp.path());
    bool horizontalSessionMatches = splitSession.size() == 2;
    for (const WorkspaceSessionTabState& tab : splitSession) {
        horizontalSessionMatches = horizontalSessionMatches
            && expectedHorizontalScroll.contains(tab.viewId)
            && tab.horizontalScrollValue
                   == expectedHorizontalScroll.value(tab.viewId);
    }
    expect("workspace session records both view locations",
           splitSession.size() == 2
               && splitSession.at(0).groupIndex
                      != splitSession.at(1).groupIndex
               && !splitSession.at(0).viewId.isEmpty()
               && !splitSession.at(1).viewId.isEmpty()
               && horizontalSessionMatches);

    QWidget restoredSplitHost;
    auto* restoredSplitLayout =
        new QVBoxLayout(&restoredSplitHost);
    restoredSplitLayout->setContentsMargins(0, 0, 0, 0);
    auto* restoredInitialTabs =
        new QTabWidget(&restoredSplitHost);
    restoredSplitLayout->addWidget(restoredInitialTabs);
    TabManager restoredManager(restoredInitialTabs);
    restoredManager.setWorkspaceScope({temp.path()}, temp.path());
    restoredManager.enableSplitLayout(&restoredSplitHost);
    QObject::connect(
        &restoredManager,
        &TabManager::tabCreated,
        &restoredSplitHost,
        [](MyCodeEditor* editor) {
            if (!editor)
                return;
            editor->setLineWrapMode(QPlainTextEdit::NoWrap);
            if (QScrollBar* bar = editor->horizontalScrollBar())
                bar->setRange(0, qMax(200, bar->maximum()));
        });
    restoredSplitHost.resize(900, 620);
    restoredSplitHost.show();
    const QStringList restoredSessionFiles =
        restoredManager.restoreWorkspaceSessionTabs(
            temp.path(), splitSession);
    QCoreApplication::processEvents();
    bool restoredHorizontalScroll =
        restoredSessionFiles.size() == 2
        && restoredManager.editorCount() == 2;
    for (MyCodeEditor* editor : restoredManager.openEditors()) {
        const QString viewId =
            editor->property("editorViewId").toString();
        restoredHorizontalScroll = restoredHorizontalScroll
            && expectedHorizontalScroll.contains(viewId)
            && editor->horizontalScrollBar()
            && editor->horizontalScrollBar()->value()
                   == expectedHorizontalScroll.value(viewId);
    }
    expect("workspace session restores each view horizontal scroll",
           restoredHorizontalScroll);
    manager.toggleCurrentSplitMaximized();
    expect("current split maximizes temporarily",
           manager.editorSplitController()
               ->isGroupMaximized());
    manager.toggleCurrentSplitMaximized();
    expect("current split restores exactly",
           !manager.editorSplitController()
                ->isGroupMaximized());

    QTextCursor pendingEdit(managedDocument->textDocument());
    pendingEdit.movePosition(QTextCursor::End);
    pendingEdit.insertText(
        QStringLiteral("// pending local change\n"));
    const QString externalOnlyFile =
        temp.filePath(QStringLiteral("external_only.sv"));
    QFile externalOnlyFixture(externalOnlyFile);
    bool wroteExternalOnly =
        externalOnlyFixture.open(
            QIODevice::WriteOnly
            | QIODevice::Text
            | QIODevice::Truncate);
    if (wroteExternalOnly) {
        QTextStream(&externalOnlyFixture) << initialText;
        externalOnlyFixture.close();
    }
    expect("second pending-state fixture opens",
           wroteExternalOnly
               && manager.openFileInTab(externalOnlyFile));
    SharedDocument* externalOnlyDocument =
        manager.sharedDocumentForEditor(
            manager.getCurrentEditor());
    externalOnlyDocument->setExternalState(
        SharedDocumentExternalState::ExternallyModified);

    int centralizedPromptCount = 0;
    QList<PendingDocumentChange> reviewedChanges;
    manager.unsavedDocumentManagerForTesting()
        ->setDecisionProvider(
            [&centralizedPromptCount, &reviewedChanges](
                const QList<PendingDocumentChange>& changes,
                QWidget*) {
                ++centralizedPromptCount;
                reviewedChanges = changes;
                return UnsavedDocumentBatchDecision::DiscardAll;
            });
    expect("window close review centralizes dirty and external states",
           manager.resolvePendingDocuments(nullptr)
               && centralizedPromptCount == 1
               && reviewedChanges.size() == 2);
    bool sawUnsaved = false;
    bool sawExternal = false;
    for (const PendingDocumentChange& change : reviewedChanges) {
        sawUnsaved =
            sawUnsaved
            || change.kind
                   == PendingDocumentChangeKind::Unsaved;
        sawExternal =
            sawExternal
            || change.kind
                   == PendingDocumentChangeKind::
                       ExternallyModified;
    }
    expect("centralized review preserves explicit state classes",
           sawUnsaved && sawExternal);

    manager.flushCrashRecovery();
    CrashRecoveryListResult recoveryList =
        manager.listCrashRecoveryCandidates(temp.path());
    expect("dirty document has a deterministic recovery snapshot",
           recoveryList.succeeded()
               && recoveryList.candidates.size() == 1);
    const CrashRecoveryCandidate pendingCandidate =
        recoveryList.candidates.isEmpty()
        ? CrashRecoveryCandidate()
        : recoveryList.candidates.first();
    const int documentEditCountBeforeRecoveryReads =
        managerEditedSpy.size();
    const CrashRecoveryReadResult comparison =
        manager.compareCrashRecoveryCandidate(
            pendingCandidate.recoveryId,
            temp.path());
    const CrashRecoveryRecoverResult recovered =
        manager.recoverCrashRecoveryText(
            pendingCandidate.recoveryId,
            temp.path());
    expect("comparison and recovery are structured read-only operations",
           comparison.status
                   == CrashRecoveryStatus::Success
               && recovered.status
                      == CrashRecoveryStatus::Success
               && recovered.text.contains(
                   QStringLiteral(
                       "pending local change"))
               && managerEditedSpy.size()
                      == documentEditCountBeforeRecoveryReads);

    const CrashRecoveryApplyResult dirtyApply =
        manager.applyCrashRecoveryCandidate(
            comparison.candidate);
    expect("recovery refuses to overwrite a dirty open document",
           dirtyApply.status
               == CrashRecoveryStatus::IdentityMismatch
               && managedDocument->textDocument()
                      ->toPlainText()
                      .contains(
                          QStringLiteral(
                              "pending local change")));

    // End the old storage session rather than merely constructing a second
    // live owner. The original UI continues in a separate isolated namespace.
    manager.setCrashRecoveryService(std::make_unique<CrashRecoveryService>(
        temp.filePath(QStringLiteral("continuing-recovery"))));
    manager.flushCrashRecovery();
    QTabWidget restartedRecoveryTabs;
    TabManager restartedRecoveryManager(
        &restartedRecoveryTabs);
    QSignalSpy recoveryAvailableSpy(
        &restartedRecoveryManager,
        &TabManager::
            crashRecoveryCandidatesAvailable);
    restartedRecoveryManager
        .setCrashRecoveryService(
            std::make_unique<CrashRecoveryService>(
                recoveryStorage.path()));
    restartedRecoveryManager.setWorkspaceScope(
        {temp.path()},
        temp.path());
    expect("workspace activation reports abnormal-start candidates",
           recoveryAvailableSpy.size() == 1
               && recoveryAvailableSpy.first()
                      .at(1)
                      .toInt()
                      == 1);
    const CrashRecoveryApplyResult applied =
        restartedRecoveryManager
            .applyCrashRecoveryCandidate(
                comparison.candidate);
    QFile unchangedSource(reassignedFile);
    QString unchangedSourceText;
    if (unchangedSource.open(
            QIODevice::ReadOnly
            | QIODevice::Text)) {
        unchangedSourceText =
            QString::fromUtf8(
                unchangedSource.readAll());
        unchangedSource.close();
    }
    SharedDocument* recoveredDocument =
        restartedRecoveryManager
            .sharedDocumentForEditor(
                restartedRecoveryManager
                    .getCurrentEditor());
    expect("reviewed recovery applies only to dirty in-memory state",
           applied.status
                   == CrashRecoveryStatus::Success
               && applied.openedView
               && recoveredDocument
               && recoveredDocument->dirty()
               && recoveredDocument
                      ->externalState()
                      == (comparison.candidate
                                  .sourceState
                              == CrashRecoverySourceState::
                                  ExternallyModified
                          ? SharedDocumentExternalState::
                                Conflict
                          : SharedDocumentExternalState::
                                Current)
               && recoveredDocument
                      ->textDocument()
                      ->toPlainText()
                      .contains(
                          QStringLiteral(
                              "pending local change"))
               && !unchangedSourceText.contains(
                   QStringLiteral(
                       "pending local change")));
    expect("recovered text synchronizes document queries and editor cache",
           recoveredDocument
               && restartedRecoveryManager
                      .getPlainTextFromOpenFile(
                          reassignedFile)
                      == recovered.text
               && restartedRecoveryManager
                      .getCurrentEditor()
               && restartedRecoveryManager
                      .getCurrentEditor()
                      ->cachedDocumentText()
                      == recovered.text);
    expect("recovered document is reported unsaved at the reviewed revision",
           recoveredDocument
               && restartedRecoveryManager
                      .hasUnsavedChanges()
               && recoveredDocument
                      ->textRevision()
                      == static_cast<std::uint64_t>(
                          applied.documentRevision)
               && restartedRecoveryManager
                      .getCurrentEditor()
                      ->semanticDocumentRevision()
                      == recoveredDocument
                             ->textRevision());

    restartedRecoveryManager.flushCrashRecovery();
    const CrashRecoveryOperationResult discarded =
        manager.discardCrashRecoveryCandidate(
            manager.listCrashRecoveryCandidates(temp.path()).candidates.value(0).recoveryId,
            temp.path());
    expect("owning-session discard leaves the recovered session intact",
           discarded.succeeded()
               && manager
                      .listCrashRecoveryCandidates(
                          temp.path())
                      .candidates.isEmpty()
               && restartedRecoveryManager.listCrashRecoveryCandidates(temp.path()).candidates.size() == 1);

    QTextCursor firstRecoveryEdit(
        managedDocument->textDocument());
    firstRecoveryEdit.movePosition(QTextCursor::End);
    firstRecoveryEdit.insertText(
        QStringLiteral("// recovery cycle first\n"));
    manager.flushCrashRecovery();
    recoveryList =
        manager.listCrashRecoveryCandidates(
            temp.path());
    const CrashRecoveryCandidate firstCycleCandidate =
        recoveryList.candidates.isEmpty()
        ? CrashRecoveryCandidate()
        : recoveryList.candidates.first();
    QTextCursor secondRecoveryEdit(
        managedDocument->textDocument());
    secondRecoveryEdit.movePosition(QTextCursor::End);
    secondRecoveryEdit.insertText(
        QStringLiteral("// recovery cycle second\n"));
    const CrashRecoveryListResult beforeCheckpoint =
        manager.listCrashRecoveryCandidates(
            temp.path());
    const int editsBeforeCheckpoint =
        managerEditedSpy.size();
    manager.checkpointCrashRecovery();
    manager.flushCrashRecovery();
    const CrashRecoveryListResult afterCheckpoint =
        manager.listCrashRecoveryCandidates(
            temp.path());
    expect("revision cycle defers repeated writes until an explicit checkpoint",
           !firstCycleCandidate.recoveryId.isEmpty()
               && beforeCheckpoint.candidates.size() == 1
               && beforeCheckpoint.candidates.first()
                      .documentRevision
                      == firstCycleCandidate
                             .documentRevision
               && afterCheckpoint.candidates.size() == 1
               && afterCheckpoint.candidates.first()
                      .documentRevision
                      > firstCycleCandidate
                            .documentRevision
               && managerEditedSpy.size()
                      == editsBeforeCheckpoint);

    FileCommandCoordinator closeCoordinator(
        &manager,
        nullptr);
    QCloseEvent closeEvent;
    closeCoordinator.handleCloseEvent(
        &closeEvent,
        &splitHost);
    expect("accepted normal window close clears recovery snapshots",
           closeEvent.isAccepted()
               && manager
                      .listCrashRecoveryCandidates(
                          temp.path())
                      .candidates.isEmpty());

    runUnifiedRegionDocuments();
    exerciseTabIdentityGroupingAndBatchClose();
    runLongPathRecoveryRegression();

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
