#include "mainwindow.h"
#include "analysisscheduler.h"
#include "activitylogservice.h"
#include "contextworkspacecontroller.h"
#include "panellayoutcontroller.h"
#include "panel_tab_test_utils.h"
#include "semanticindex.h"
#include "tabmanager.h"
#include "editorsplitcontroller.h"
#include "temporaryeditorcontextprovider.h"
#include "temporaryeditorcontextview.h"
#include "temporaryeditorsession.h"
#include "liveinsightscontextprovider.h"
#include "workspacemanager.h"
#include "testuistyle.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QDialog>
#include <QSettings>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QToolButton>
#include <QTimer>
#include <QTreeWidget>
#include <QDir>
#include <QtTest>
#include <qt_windows.h>

namespace {
bool writeText(const QString& path, const QString& text)
{
    QFile file(path);
    const auto bytes = text.toUtf8();
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(bytes) == bytes.size();
}
PanelLayoutController* panels(MainWindow& window)
{
    for (auto* child : window.children())
        if (auto* controller = dynamic_cast<PanelLayoutController*>(child)) return controller;
    return nullptr;
}
void isolate(MainWindow& window, const QString& root)
{
    window.workspaceManager->setRecentWorkspacePersistenceEnabledForTesting(false);
    window.tabManager->setCrashRecoveryService(std::make_unique<CrashRecoveryService>(root + "/recovery"));
    window.tabManager->unsavedDocumentManagerForTesting()->setDecisionProvider(
        [](const auto&, QWidget*) { return UnsavedDocumentBatchDecision::DiscardAll; });
    window.resize(1100, 760);
    window.show();
}
}

class DelayedConsumerGenerationTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase()
    {
        wchar_t path[32768]{};
        const DWORD size = GetModuleFileNameW(GetModuleHandleW(L"libzeroslack_core.dll"), path, 32768);
        QVERIFY(size > 0);
        qInfo().noquote() << "Loaded core:" << QString::fromWCharArray(path, int(size));
        QVERIFY(initializeUiStyleForTest());
    }

    void candidateActivationChecksSource_data()
    {
        QTest::addColumn<QString>("change");
        for (const char* value : {"current", "dirty", "same_dirty", "indexed_dirty", "disk", "format_only", "deleted"})
            QTest::newRow(value) << QString::fromLatin1(value);
    }
    void candidateActivationChecksSource()
    {
        QFETCH(QString, change);
        QTemporaryDir fixture; QVERIFY(fixture.isValid());
        const QString initial = fixture.filePath("initial.sv"), target = fixture.filePath("target.sv");
        const QString source = "module target;\n  logic chosen_signal;\nendmodule\n";
        QVERIFY(writeText(initial, "module initial; endmodule\n"));
        QVERIFY(writeText(target, source));
        MainWindow window; isolate(window, fixture.path());
        QVERIFY(window.workspaceManager->openWorkspace(fixture.path()));
        const bool liveTarget = change == "dirty" || change == "same_dirty" || change == "indexed_dirty";
        QVERIFY(window.tabManager->openFileInTab(liveTarget ? target : initial));
        QString indexedSource = source;
        QTRY_VERIFY_WITH_TIMEOUT(!window.workspaceManager->isWorkspaceScanActive()
            && !window.analysisScheduler->isSemanticAnalysisActive()
            && SemanticIndex::getInstance()->getCachedFileContent(target) == source, 10000);
        if (change == "indexed_dirty") {
            indexedSource.prepend("// indexed unsaved prefix\n");
            QTextCursor cursor(window.tabManager->getCurrentEditor()->document());
            cursor.insertText("// indexed unsaved prefix\n");
        }
        QTRY_VERIFY_WITH_TIMEOUT(!window.workspaceManager->isWorkspaceScanActive()
            && !window.analysisScheduler->isSemanticAnalysisActive()
            && SemanticIndex::getInstance()->getCachedFileContent(target) == indexedSource, 10000);
        auto* controller = window.findChild<ContextWorkspaceController*>();
        QVERIFY(controller);
        EditorLocation start; start.filePath = change == "same_dirty" ? target : initial;
        const auto resource = TemporaryEditorContextProvider::resourceForLocation(start, fixture.path());
        QVERIFY(controller->openResource(resource, {ContextSurface::Docked, ContextPersistence::Kept}));
        auto* view = qobject_cast<TemporaryEditorContextView*>(controller->viewForResource(resource.stableKey()));
        QVERIFY(view && view->editor());
        auto* session = view->findChild<TemporaryEditorSession*>();
        QVERIFY(session);
        QCOMPARE(session->editor(), view->editor());
        // The search toolbar is retired; its retained session boundary still
        // rejects candidates whose indexed source no longer matches the document.
        EditorSearchCandidate candidate;
        candidate.type = EditorSearchCandidateType::Symbol;
        candidate.title = "chosen_signal";
        candidate.location.filePath = target;
        candidate.location.line = change == "indexed_dirty" ? 3 : 2;
        candidate.location.column = 9;
        candidate.sourceTextSha256 = QCryptographicHash::hash(
            SemanticIndex::getInstance()->getCachedFileContent(target).toUtf8(), QCryptographicHash::Sha256);
        QVERIFY(candidate.isValid());
        const int history = view->historyCount();
        QTimer dismissMissingFile;
        connect(&dismissMissingFile, &QTimer::timeout, &window, [] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) dialog->reject();
        });
        QSignalSpy rejected(view, &TemporaryEditorContextView::openFailed);
        MyCodeEditor* targetEditor = window.tabManager->getDocumentModel()->editorForFile(target);
        if (change == "dirty" || change == "same_dirty") {
            QVERIFY(targetEditor);
            QTextCursor cursor(targetEditor->document());
            cursor.insertText("// inserted before the candidate source\n");
        } else if (change == "disk") {
            QVERIFY(writeText(target, "// inserted on disk\n" + source));
        } else if (change == "format_only") {
            QString crlf = source; crlf.replace("\n", "\r\n");
            QVERIFY(writeText(target, crlf));
        } else if (change == "deleted") {
            QVERIFY(QFile::remove(target));
            dismissMissingFile.start(10);
        }
        const bool acceptsSource = change == "current" || change == "indexed_dirty" || change == "format_only";
        QCOMPARE(session->openSearchCandidate(candidate), acceptsSource);
        dismissMissingFile.stop();
        if (acceptsSource) {
            QCOMPARE(rejected.size(), 0);
            QVERIFY(EditorFileIdentity::same(view->currentLocation().filePath, target));
            QCOMPARE(view->editor()->textCursor().blockNumber(), change == "indexed_dirty" ? 2 : 1);
        } else {
            QCOMPARE(rejected.size(), 1);
            QVERIFY(EditorFileIdentity::same(view->currentLocation().filePath, start.filePath));
            QCOMPARE(view->historyCount(), history);
            if (change == "dirty" || change == "same_dirty") targetEditor->undo();
            else QVERIFY(writeText(target, source));
            candidate.sourceTextSha256 = QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha256);
            QVERIFY(session->openSearchCandidate(candidate));
            QCOMPARE(rejected.size(), 1);
            QVERIFY(EditorFileIdentity::same(view->currentLocation().filePath, target));
            QCOMPARE(view->editor()->textCursor().blockNumber(), 1);
        }
        QVERIFY(window.close());
    }

    void registeredPanelReportsOpenFailure()
    {
        QTemporaryDir fixture; QVERIFY(fixture.isValid());
        const auto initial = fixture.filePath("initial.sv"), target = fixture.filePath("target.sv");
        QVERIFY(writeText(initial, "module initial; endmodule\n"));
        QVERIFY(writeText(target, "module target; endmodule\n"));
        MainWindow window; isolate(window, fixture.path());
        QVERIFY(window.workspaceManager->openWorkspace(fixture.path()));
        QVERIFY(window.tabManager->openFileInTab(initial));
        QTRY_VERIFY_WITH_TIMEOUT(!window.workspaceManager->isWorkspaceScanActive()
            && !window.analysisScheduler->isSemanticAnalysisActive()
            && !SemanticIndex::getInstance()->getCachedFileContent(initial).isEmpty(), 10000);
        auto* controller = window.findChild<ContextWorkspaceController*>(); QVERIFY(controller);
        const auto resource = LiveInsightsContextProvider::resourceForKind(LiveInsightKind::State, fixture.path());
        QVERIFY(controller->openResource(resource, {ContextSurface::Docked, ContextPersistence::Kept}));
        auto* view = qobject_cast<LiveInsightsContextView*>(controller->viewForResource(resource.stableKey()));
        QVERIFY(view);
        LiveInsightsContextView::TargetCandidate candidate;
        candidate.label = "initial"; candidate.fileName = initial; candidate.moduleName = "initial";
        QVERIFY(view->applyTargetCandidate(candidate));
        QTRY_VERIFY_WITH_TIMEOUT(view->surfaceForTest(), 5000);
        QStringList messages;
        view->surfaceForTest()->setStatusHandler([&](const QString& message, int) { messages.append(message); });
        auto* tree = view->findChild<QTreeWidget*>("rtlInsightsTree");
        QVERIFY(tree);
        auto* registry=window.tabManager->editorSplitController();
        QPointer<QWidget> activeBeforeFailure=registry->activeGroup()->currentWidget();
        auto* initialEditor=window.tabManager->contextEditor();
        QVERIFY(initialEditor);
        // A retained action row uses the presenter's role contract. Navigation
        // remains the registered MainWindow route; only status is observed.
        auto* row = new QTreeWidgetItem(tree, {"target"});
        row->setData(0, Qt::UserRole, target);
        row->setData(0, Qt::UserRole + 1, 1);
        row->setData(0, Qt::UserRole + 2, 1);
        QVERIFY(QFile::remove(target));
        QVERIFY(QDir().mkdir(target));
        QTimer dismiss;
        connect(&dismiss, &QTimer::timeout, &window, [] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) dialog->reject();
        });
        dismiss.start(10);
        QVERIFY(QMetaObject::invokeMethod(tree, "itemDoubleClicked", Qt::DirectConnection,
            Q_ARG(QTreeWidgetItem*, row), Q_ARG(int, 0)));
        dismiss.stop();
        QCOMPARE(registry->activeGroup()->currentWidget(),activeBeforeFailure.data());
        QVERIFY(EditorFileIdentity::same(window.tabManager->getDocumentForEditor(initialEditor).fileName, initial));
        bool reported = false;
        for (const auto& message : messages)
            reported |= message.contains("jump failed");
        QVERIFY(reported);
        QVERIFY(QDir().rmdir(target));
        QVERIFY(writeText(target, "module target; endmodule\n"));
        QVERIFY(QMetaObject::invokeMethod(tree, "itemDoubleClicked", Qt::DirectConnection,
            Q_ARG(QTreeWidgetItem*, row), Q_ARG(int, 0)));
        QVERIFY(EditorFileIdentity::same(window.tabManager->getCurrentDocument().fileName, target));
        QVERIFY(window.close());
    }

    void activityPreservesSelectionAndViewport()
    {
        QTemporaryDir fixture;
        QVERIFY(fixture.isValid());
        MainWindow window;
        isolate(window, fixture.path());
        auto* layout = panels(window);
        QVERIFY(layout);
        layout->setAnimationsEnabled(false);
        layout->setBottomCollapsed(true);
        QVERIFY(PanelTabTest::reopen(layout, "activity"));
        auto* output = window.findChild<QPlainTextEdit*>("activityOutputText");
        QVERIFY(output);
        auto* service = ActivityLogService::getInstance();
        service->clear();
        for (int i = 0; i < 320; ++i)
            service->append("test", ActivityLogLevel::Info, QStringLiteral("Reading row [%1]").arg(i));
        QTRY_VERIFY(output->toPlainText().contains("Reading row [319]"));
        const auto selected = output->document()->find("Reading row [102]");
        QVERIFY(!selected.isNull());
        output->setTextCursor(selected);
        output->centerCursor();
        const int scroll = output->verticalScrollBar()->value();
        QVERIFY(scroll > 0 && scroll < output->verticalScrollBar()->maximum());
        for (bool addEvent : {false, true}) {
            layout->setBottomCollapsed(true);
            QVERIFY(!output->isVisible());
            QSignalSpy changes(output->document(), &QTextDocument::contentsChanged);
            if (addEvent)
                service->append("test", ActivityLogLevel::Warning, "Added while hidden");
            QVERIFY(PanelTabTest::click(layout, "activity"));
            QTRY_VERIFY(output->isVisible() && !output->visibleRegion().isEmpty());
            QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
            if (addEvent) {
                QTRY_COMPARE(output->toPlainText().count("Added while hidden"), 1);
                QCOMPARE(service->unreadCount(), 0);
            } else {
                QCOMPARE(changes.count(), 0);
            }
            QCOMPARE(output->textCursor().selectedText(), QStringLiteral("Reading row [102]"));
            QCOMPARE(output->verticalScrollBar()->value(), scroll);
        }
        service->clear();
        QVERIFY(window.close());
    }

    void activityRetentionAndPartialReads()
    {
        auto* service = ActivityLogService::getInstance();
        service->clear();
        QSignalSpy badges(service, &ActivityLogService::unreadChanged);
        service->append("test", ActivityLogLevel::Info, "routine");
        QCOMPARE(badges.count(), 0);
        service->append("test", ActivityLogLevel::Error, "old error");
        const auto error = service->events().constLast().sequence;
        service->append("test", ActivityLogLevel::Trace, "attention", -1, {}, true);
        service->append("test", ActivityLogLevel::Warning, "warning");
        QCOMPARE(service->unreadCount(), 3);
        QCOMPARE(service->unreadLevel(), ActivityLogLevel::Error);
        service->markReadThrough(error);
        QCOMPARE(service->unreadCount(), 2);
        QCOMPARE(service->unreadLevel(), ActivityLogLevel::Warning);
        QCOMPARE(service->eventsAfter(error).size(), 2);
        for (int i = 0; i < 2000; ++i)
            service->append("test", ActivityLogLevel::Info, QString::number(i));
        const auto retained = service->eventsAfter(error);
        QCOMPARE(retained.size(), 2000);
        QCOMPARE(retained.constFirst().message, "0");
        QCOMPARE(service->unreadCount(), 0);
        QCOMPARE(service->unreadLevel(), ActivityLogLevel::Info);
        QVERIFY(service->eventsAfter(retained.constLast().sequence).isEmpty());
        service->clear();
        service->append("test", ActivityLogLevel::Warning, "after clear");
        QCOMPARE(service->eventsAfter(error).size(), 1);
        QCOMPARE(service->unreadCount(), 1);
        service->clear();
    }

    void activityFlushInterleavings_data()
    {
        QTest::addColumn<QString>("transition");
        for (const char* value : {"flush", "clear", "hide", "close"})
            QTest::newRow(value) << QString::fromLatin1(value);
    }
    void activityFlushInterleavings()
    {
        QFETCH(QString, transition);
        QTemporaryDir fixture; QVERIFY(fixture.isValid());
        auto window = std::make_unique<MainWindow>(); isolate(*window, fixture.path());
        auto* layout = panels(*window); QVERIFY(layout);
        layout->setAnimationsEnabled(false);
        layout->setBottomCollapsed(true);
        QVERIFY(!PanelTabTest::group(layout, "activity"));
        QVERIFY(PanelTabTest::reopen(layout, "activity"));
        QVERIFY(PanelTabTest::visible(layout, "activity"));
        QPointer<QPlainTextEdit> output = window->findChild<QPlainTextEdit*>("activityOutputText");
        QVERIFY(output);
        QTRY_VERIFY(output->isVisible() && !output->visibleRegion().isEmpty());
        QCoreApplication::processEvents();
        auto* service = ActivityLogService::getInstance();
        service->clear();
        const QString first = "R5 pending visible activity", second = "R5 retained after clear";
        service->append("R5", ActivityLogLevel::Warning, first);
        QVERIFY(!output->toPlainText().contains(first));
        QCOMPARE(service->unreadCount(), 1);
        if (transition == "close") {
            QVERIFY(window->close());
            window.reset();
            QVERIFY(output.isNull());
            QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
            service->clear();
            return;
        }
        if (transition == "clear") {
            auto* clear = window->findChild<QAction*>("activityLogClearAction"); QVERIFY(clear);
            clear->trigger();
            service->append("R5", ActivityLogLevel::Warning, second);
        } else if (transition == "hide") {
            layout->setBottomCollapsed(true);
            QVERIFY(!output->isVisible());
        }
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
        if (transition == "hide") {
            QCOMPARE(service->unreadCount(), 1);
            QVERIFY(PanelTabTest::click(layout, "activity"));
            QTRY_VERIFY(output->isVisible());
            QCoreApplication::processEvents();
        }
        const QString expected = transition == "clear" ? second : first;
        QTRY_VERIFY(output->toPlainText().contains(expected));
        QCOMPARE(output->toPlainText().count(expected), 1);
        if (transition == "clear") QVERIFY(!output->toPlainText().contains(first));
        QCOMPARE(service->unreadCount(), 0);
        if (service->events().size()!=1)
            for (const auto& event:service->events()) qWarning()<<"activity-event"<<event.message;
        QCOMPARE(service->events().size(), 1);
        QVERIFY(window->close());
        service->clear();
    }
};

int main(int argc, char** argv)
{
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QTemporaryDir settings;
    if (!settings.isValid()) return 2;
    QCoreApplication::setOrganizationName("ZeroSlack");
    QCoreApplication::setApplicationName("ZeroSlack");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settings.path());
    qputenv("ZEROSLACK_SESSION_STORAGE_PATH", settings.filePath("sessions.ini").toUtf8());
    DelayedConsumerGenerationTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "delayed_consumer_generation_test.moc"
