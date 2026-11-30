#include "../src/integrations/simdock/simdockcontextprovider.h"
#include "../src/integrations/simdock/simdockcontextview.h"
#include "applicationthememanager.h"
#include "contextworkspacecontroller.h"
#include "contextdockhost.h"
#include "contextfloatingwindow.h"
#include "mainwindow.h"
#include "tabmanager.h"
#include "navigationwidget.h"
#include "navigationpanecoordinator.h"
#include "panellayoutcontroller.h"
#include "linkedcontextcontroller.h"
#include "../src/simulation/simdock/ui/workbench.h"
#include "workspacemanager.h"
#include "workspacesessioncoordinator.h"
#include "settingscenterservice.h"
#include "testuistyle.h"
#include "version.h"
#include <QAbstractButton>
#include <QAbstractItemView>
#include <QCloseEvent>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDockWidget>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDrag>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QCursor>
#include <QDropEvent>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QMenu>
#include <QPlainTextEdit>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTabBar>
#include <QTabWidget>
#include <QTextDocument>
#include <QTimer>
#include <QtTest>
#include <functional>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include "templatemanagerdialog.h"
#include "workspacesessionstateservice.h"
namespace {
bool put(const QString &path, const QByteArray &data)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
QByteArray get(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
}

class NativeMainWindowIntegrationTest : public QObject
{
    Q_OBJECT
    QString report;
    QJsonArray captures;
    void screenshot(QWidget &window, const QString &name)
    {
        if (report.isEmpty()) return;
        QTest::qWait(100);
        const bool native = QGuiApplication::platformName() == "windows";
        const auto pixels = window.grab();
        QVERIFY(!pixels.isNull());
        QVERIFY(pixels.save(QDir(report).filePath(name + ".png")));
        if (native) {
            const auto origin = window.mapToGlobal(QPoint());
            const auto desktopPixels = window.screen()->grabWindow(0, origin.x(), origin.y(), window.width(), window.height());
            QVERIFY(desktopPixels.save(QDir(report).filePath(name + "-native.png")));
        }
        captures.append(QJsonObject{{"file", name + ".png"}, {"capture", "QWidget::grab on live platform"},
            {"platform", QGuiApplication::platformName()}, {"nativeCompanion", native ? name + "-native.png" : QString()},
            {"logicalWidth", window.width()}, {"logicalHeight", window.height()},
            {"pixelWidth", pixels.width()}, {"pixelHeight", pixels.height()}, {"dpr", window.devicePixelRatioF()}});
    }
private slots:
    void initTestCase()
    {
        report = qEnvironmentVariable("ZEROSLACK_NATIVE_REPORT");
        if (!report.isEmpty()) QVERIFY(QDir().mkpath(report));
    }
    void legacyAssetWorkspaceKeepsFilesAndLocalTools()
    {
        QTemporaryDir workspace;
        QVERIFY(workspace.isValid());
        const auto source = workspace.filePath("rtl/uart.sv");
        const auto references = workspace.filePath(".zeroslack/xips-references.json");
        const QByteArray hdl = "module uart(input logic clk); endmodule\n";
        const QByteArray receipt = R"({"assets":[{"assetId":"example","revision":"rev1","path":"rtl/uart.sv"}]})";
        QVERIFY(put(source, hdl));
        QVERIFY(put(references, receipt));
        ContextResource previous;
        previous.providerId = "xips";
        previous.resourceId = "browser";
        previous.uri = QUrl("xips://library");
        WorkspaceSessionState session;
        session.workspaceRoot = workspace.path();
        auto& state = session.ui.contextWorkspace;
        state.valid = true;
        state.pinnedResources.append(previous.toVariantMap());
        state.activePinnedResourceKey = previous.stableKey();
        state.providerStates.insert("xips", QVariantMap{{"revision", "rev1"}});
        WorkspaceSessionStateService storage(qEnvironmentVariable("ZEROSLACK_SESSION_STORAGE_PATH"));
        QVERIFY(storage.save(session).saved);
        MainWindow window;
        window.workspaceManager->setRecentWorkspacePersistenceEnabledForTesting(false);
        window.show();
        auto *sessions = window.findChild<WorkspaceSessionCoordinator *>();
        QVERIFY(sessions && sessions->openWorkspace(workspace.path()));
        auto *context = window.findChild<ContextWorkspaceController *>();
        QVERIFY(context);
        QVERIFY(!context->openTool("xips"));
        QVERIFY(!window.findChild<QAction *>("contextRail.xips"));
        QVERIFY(window.tabManager->openFileInTab(source));
        auto *manage = window.findChild<QAction *>("manageSimulationTemplates");
        QVERIFY(manage);
        auto *menu = qobject_cast<QMenu *>(manage->parent());
        QVERIFY(menu);
        menu->popup(window.mapToGlobal(QPoint(80, 80)));
        QTRY_VERIFY(menu->isVisible());
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(manage).center());
        auto *templates = window.findChild<TemplateManagerDialog *>();
        QVERIFY(templates && templates->isVisible());
        QVERIFY(!templates->findChild<QWidget *>("updateInXips"));
        templates->reject();
        QVERIFY(window.openSimDockTarget(workspace.path(), {}, nullptr));
        QVERIFY(window.close());
        QCOMPARE(get(source), hdl);
        QCOMPARE(get(references), receipt);
        const auto saved = storage.load(workspace.path());
        QVERIFY(saved.loaded);
        QVERIFY(!saved.state.ui.contextWorkspace.providerStates.contains("xips"));
    }
    void unifiedTabRegionsInActualMainWindow()
    {
        QTemporaryDir fixture;
        QVERIFY(fixture.isValid());
        const auto file=fixture.filePath("regions.sv");
        QVERIFY(put(file,"module regions;\nendmodule\n"));
        MainWindow window;
        const auto screen=window.screen()->availableGeometry();
        window.resize(qMin(1450,screen.width()-24),qMin(900,screen.height()-48));
        window.move(screen.topLeft()+QPoint(12,12)); window.show();
        window.workspaceManager->setRecentWorkspacePersistenceEnabledForTesting(false);
        auto* sessions=window.findChild<WorkspaceSessionCoordinator*>();
        QVERIFY(sessions && sessions->openWorkspace(fixture.path()));
        auto* manager=window.tabManager.get(); auto* registry=manager->editorSplitController();
        QCOMPARE(registry->regions(),QStringList({"bottom","left","main","right"}));
        QVERIFY(manager->openFileInTab(file));
        auto* editor=manager->getCurrentEditor(); QVERIFY(editor);
        auto* document=manager->sharedDocumentForEditor(editor); QVERIFY(document);
        const auto identity=document->documentId(); const auto pageId=registry->pageId(editor);
        const auto viewId=editor->property("editorViewId");
        auto* files=registry->pageById("tool:files"); auto* design=registry->pageById("tool:design");
        auto* log=registry->pageById("tool:simulationLog"); QVERIFY(files && design && log);
        auto* simulation=window.simulationWorkbench()->controller();
        for (const auto& area : {QStringLiteral("left"),QStringLiteral("bottom"),QStringLiteral("right"),QStringLiteral("main")}) {
            QVERIFY(registry->movePage(editor,registry->regionGroup(area)));
            QTRY_VERIFY(editor->isVisible());
            QCOMPARE(registry->pageId(editor),pageId); QCOMPARE(editor->property("editorViewId"),viewId);
            QCOMPARE(document->documentId(),identity); QCOMPARE(document->viewCount(),1);
            editor->setFocus(); QTRY_COMPARE(manager->editorActionTarget(),editor);
            QTest::keyClicks(editor,"x"); editor->undo();
            QCOMPARE(editor->toPlainText(),QStringLiteral("module regions;\nendmodule\n"));
            screenshot(window,"code-"+area);
            if (area!=QStringLiteral("main")) {
                auto* source=registry->groupForPage(editor);
                auto* target=registry->regionGroup(QStringLiteral("main"));
                bool started=false,entered=false,moved=false,dropped=false;
                const auto connection=connect(registry,&EditorSplitController::tabDragStarted,&window,[&](QDrag* drag) {
                    started=true;
                    const QPoint position=target->rect().center();
                    QDragEnterEvent enter(position,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(target,&enter);entered=enter.isAccepted();
                    QDragMoveEvent moving(position,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(target,&moving);moved=moving.isAccepted();
                    QDropEvent drop(position,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);
                    QApplication::sendEvent(target,&drop);dropped=drop.isAccepted();
                });
                auto* sourceBar=source->tabBar();
                const QPoint press=sourceBar->tabRect(source->indexOf(editor)).center();
                QTest::mousePress(sourceBar,Qt::LeftButton,Qt::NoModifier,press);
                const QPoint end=press+QPoint(0,100);
                QMouseEvent move(QEvent::MouseMove,end,sourceBar->mapToGlobal(end),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(sourceBar,&move);
                QTest::mouseRelease(sourceBar,Qt::LeftButton,Qt::NoModifier,press);
                disconnect(connection);
                QVERIFY(started && entered && moved && dropped);
                QCOMPARE(registry->groupForPage(editor),target);
                QTRY_COMPARE(manager->editorActionTarget(),editor);
                QCOMPARE(registry->pageId(editor),pageId);
                QCOMPARE(document->viewCount(),1);
                screenshot(window,"drop-back-from-"+area);
            }
        }
        auto* pane=window.findChild<NavigationPaneCoordinator*>(); QVERIFY(pane);
        auto* linked=window.findChild<LinkedContextController*>(); QVERIFY(linked);
        auto* linkedSource=registry->createSplit(registry->regionGroup("left"),EditorSplitDirection::Below);
        QVERIFY(linkedSource && registry->movePage(editor,linkedSource));
        const auto linkedGroupId=registry->groupId(linkedSource);
        QVERIFY(registry->activatePage(editor));
        QVERIFY(linked->setActive(true));
        QTRY_VERIFY(editor->isVisibleTo(&window));
        QCOMPARE(registry->regionForGroup(registry->groupForPage(editor)),QStringLiteral("main"));
        QCOMPARE(registry->groupById(linkedGroupId),linkedSource);
        editor->insertPlainText("// linked\n"); editor->undo();
        QCOMPARE(editor->toPlainText(),QStringLiteral("module regions;\nendmodule\n"));
        screenshot(window,"linked-from-left");
        QVERIFY(linked->setActive(false));
        QCOMPARE(registry->groupForPage(editor),linkedSource);
        QCOMPARE(registry->pageId(editor),pageId);
        QCOMPARE(document->viewCount(),1);
        QVERIFY(registry->movePage(editor,registry->regionGroup("main")));
        pane->setExpanded(false,false);
        QTest::qWait(100);
        auto* origin=registry->groupForPage(editor);
        bool dragStarted=false,hoverOpened=false,enteredLeft=false;
        const auto dragConnection=connect(registry,&EditorSplitController::tabDragStarted,&window,[&](QDrag* drag) {
            dragStarted=true;
            QCursor::setPos(window.centralWidget()->mapToGlobal(QPoint(2,window.centralWidget()->height()/2)));
            for (int wait=0;wait<75 && !pane->isExpanded();++wait) QTest::qWait(20);
            hoverOpened=pane->isExpanded();
            for (int wait=0;wait<50 && pane->isAnimating();++wait) QTest::qWait(20);
            auto* target=registry->regionGroup(QStringLiteral("left"));
            const QPoint position=target->tabBar()->tabRect(0).center();
            QDragEnterEvent enter(position,Qt::MoveAction,drag->mimeData(),Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(target->tabBar(),&enter);
            enteredLeft=enter.isAccepted() && registry->regionForGroup(registry->groupForPage(editor))==QStringLiteral("left");
            if (!enteredLeft) qWarning() << "Left drag entry" << enter.isAccepted() << target->size()
                << registry->regionForGroup(registry->groupForPage(editor));
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
            QApplication::sendEvent(target->tabBar(),&escape);
        });
        auto* bar=origin->tabBar();
        const QPoint press=bar->tabRect(origin->indexOf(editor)).center();
        QTest::mousePress(bar,Qt::LeftButton,Qt::NoModifier,press);
        const QPoint end=press+QPoint(0,100);
        QMouseEvent move(QEvent::MouseMove,end,bar->mapToGlobal(end),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(bar,&move);
        QTest::mouseRelease(bar,Qt::LeftButton,Qt::NoModifier,press);
        disconnect(dragConnection);
        QVERIFY(dragStarted);
        QVERIFY(hoverOpened);
        QVERIFY(enteredLeft);
        QCOMPARE(registry->groupForPage(editor),origin);
        QCOMPARE(registry->pageId(editor),pageId);
        QTRY_VERIFY(!pane->isExpanded());
        QVERIFY(manager->duplicateCurrentView()); auto* duplicate=manager->getCurrentEditor(); QVERIFY(duplicate!=editor);
        QVERIFY(registry->movePage(duplicate,registry->regionGroup("left")));
        duplicate->insertPlainText("// shared\n"); QCOMPARE(editor->toPlainText(),duplicate->toPlainText());
        editor->undo(); QVERIFY(!document->dirty()); duplicate->redo(); QVERIFY(document->dirty());
        QVERIFY(registry->movePage(files,registry->regionGroup("bottom")));
        QVERIFY(registry->movePage(design,registry->regionGroup("right")));
        auto* navigation=window.findChild<NavigationWidget*>(); QVERIFY(navigation);
        navigation->setSearchFilter(NavigationWidget::FileTab,"regions");
        navigation->setSearchFilter(NavigationWidget::DesignTab,"other");
        QCOMPARE(navigation->searchFilter(NavigationWidget::FileTab),QStringLiteral("regions"));
        QCOMPARE(navigation->searchFilter(NavigationWidget::DesignTab),QStringLiteral("other"));
        navigation->setActiveTab(NavigationWidget::FileTab); QTRY_VERIFY(files->isVisible());
        QCOMPARE(registry->regionForGroup(registry->groupForPage(files)),QStringLiteral("bottom"));
        QVERIFY(manager->editorActionTarget()==nullptr);
        QVERIFY(registry->requestPageClose(files)); QVERIFY(!registry->groupForPage(files));
        navigation->setActiveTab(NavigationWidget::FileTab); QCOMPARE(registry->pageById("tool:files"),files);
        QVERIFY(registry->movePage(log,registry->regionGroup("left")));
        QVERIFY(registry->requestPageClose(log)); QVERIFY(!registry->groupForPage(log));
        QCOMPARE(window.simulationWorkbench()->controller(),simulation);
        PanelLayoutController* panels=nullptr;
        for (auto* child : window.children()) if (auto* candidate=dynamic_cast<PanelLayoutController*>(child)) panels=candidate;
        QVERIFY(panels && panels->restorePanel("simulationLog"));
        QCOMPARE(registry->pageById("tool:simulationLog"),log);
        QCOMPARE(registry->regionForGroup(registry->groupForPage(log)),QStringLiteral("left"));
        pane->setExpanded(false,false); QVERIFY(!pane->isExpanded());
        QVERIFY(registry->activatePage(duplicate)); QTRY_VERIFY(pane->isExpanded());
        screenshot(window,"all-regions-wide");
        const int wideWidth=window.width();
        window.resize(qMin(wideWidth*2/3,qMax(680,screen.width()/3)),window.height());
        QTest::qWait(150);
        screenshot(window,"all-regions-narrow");
        if (!screen.contains(window.frameGeometry())) {
            qWarning() << "Screen" << screen << "window" << window.frameGeometry()
                       << "minimum" << window.minimumSize() << window.minimumSizeHint();
            for (auto* child : window.findChildren<QWidget*>())
                if (child->isVisible() && (child->minimumSizeHint().width() > 400 || child->minimumWidth() > 180))
                    qWarning() << child->metaObject()->className() << child->objectName() << child->size()
                               << "minimum" << child->minimumSize() << child->minimumSizeHint();
        }
        QVERIFY(screen.contains(window.frameGeometry()));
        QVERIFY2(window.width()<wideWidth,"Narrow capture must have a genuinely smaller window");
        QVERIFY(manager->saveEditorView(duplicate,false,file));
        registry->activatePage(editor); manager->closeTab(registry->groupForPage(editor)->indexOf(editor));
        QCOMPARE(document->viewCount(),1); QVERIFY(manager->openEditors().contains(duplicate));
        QVERIFY(manager->closeAllTabs());
        if (!report.isEmpty()) QVERIFY(put(QDir(report).filePath("unified-tabs.json"),QJsonDocument(QJsonObject{
            {"platform",QGuiApplication::platformName()},{"dpr",window.devicePixelRatioF()},
            {"width",window.width()},{"height",window.height()},{"sharedDocument",true},{"toolLifetime",true},{"snapshots",captures}}).toJson()));
    }
};

int main(int argc, char **argv)
{
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QTemporaryDir profile;
    if (!profile.isValid()) return 2;
    QCoreApplication::setApplicationName("ZeroSlack");
    QCoreApplication::setOrganizationName("ZeroSlack");
    QCoreApplication::setApplicationVersion(QLatin1String(APP_VERSION));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, profile.path());
    qputenv("ZEROSLACK_SESSION_STORAGE_PATH", profile.filePath("sessions.ini").toUtf8());
    qputenv("ZEROSLACK_SIMDOCK_LEGACY_SETTINGS_PATH", profile.filePath("legacy.ini").toUtf8());
    qputenv("ZEROSLACK_EDITING_TIME_STORAGE_PATH", profile.filePath("editing-time.json").toUtf8());
    if (!initializeUiStyleForTest()) return 3;
    ApplicationThemeManager::instance().applyToApplication();
    NativeMainWindowIntegrationTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "native_mainwindow_integration_test.moc"
