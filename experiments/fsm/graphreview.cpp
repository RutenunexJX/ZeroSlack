#include "applicationthememanager.h"
#include "fsmgraphservice.h"
#include "editorsemanticcontextservice.h"
#include "statetransitiontriggerservice.h"
#include "rtlinsightspanelcoordinator.h"
#include "rtlinsightviewplugins.h"
#include "semanticindexsnapshot.h"
#include "slangmanager.h"
#include "statetransitiongraphservice.h"
#include "testuistyle.h"
#include "rtlinsightsgraphconstants.h"
#include "tabmanager.h"
#include "mycodeeditor.h"
#include "navigationcommandcoordinator.h"
#include "mainwindow.h"
#include "liveinsightscontextview.h"
#include "hierarchyservice.h"
#include <QApplication>
#include <QFile>
#include <QDir>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPushButton>
#include <QStandardPaths>
#include <QTest>
#include <QTabWidget>
#include <QGraphicsItem>
#include <QDockWidget>
#include <QVBoxLayout>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

static int instanceWindowCheck(const QString& workspace, const QString& output)
{
    MainWindow window;
    window.resize(1280,900);
    window.show();
    const auto error = window.openDeskGridTarget(workspace,"leaf.sv",3,11);
    auto* editor = window.tabManager->getCurrentEditor();
    QJsonObject result{{"platform",QGuiApplication::platformName()},{"openError",error}};
    const auto bind = [&](const QString& path) {
        if (!editor) return false;
        return QTest::qWaitFor([&] {
            const auto snapshot = SemanticIndex::getInstance()->snapshotToken();
            if (!snapshot.isValid()) return false;
            const auto hierarchy = HierarchyService(snapshot).automaticDesignHierarchy();
            for (const auto& node : hierarchy.nodes) {
                if (node.instancePath != path || node.moduleType != "leaf") continue;
                HierarchyInstanceContext context;
                context.workspacePath = workspace;
                context.activeTopModule = node.rootModule;
                context.instancePath = node.instancePath;
                context.rootIdentity = node.rootId;
                context.definitionIdentity = node.definitionId;
                context.configurationIdentity = node.configurationId;
                editor->setHierarchyInstanceContext(context);
                return true;
            }
            return false;
        },20000);
    };
    const auto exits = [](QWidget* page) {
        QStringList targets;
        for (auto* view : page->findChildren<QGraphicsView*>()) {
            if (!view->isVisibleTo(page) || !view->scene()) continue;
            for (auto* edge : view->scene()->items()) {
                if (edge->data(kGraphKindRole).toString() == "transition"
                    && edge->data(kGraphPrimaryRole).toString() == "IDLE")
                    targets.append(edge->data(kGraphSecondaryRole).toString());
            }
        }
        targets.removeDuplicates();
        return targets;
    };
    bool ok = error.isEmpty() && bind("top.slow.u");
    result["boundSlow"] = ok;
    LiveInsightsContextView* section = nullptr;
    if (ok) {
        const auto position = editor->toPlainText().indexOf("cs, ns") + 1;
        auto cursor = editor->textCursor();
        cursor.setPosition(position);
        editor->setTextCursor(cursor);
        const auto context = editor->editorSemanticContextForPosition(position,true);
        editor->sourceSymbolActionRequested(SourceSymbolAction::ShowStateTransitionGraph,context);
        ok = QTest::qWaitFor([&] {
            for (auto* view : window.findChildren<LiveInsightsContextView*>()) {
                if (view->selectedKind() == LiveInsightKind::State && exits(view) == QStringList{"ERR"}) {
                    section = view;
                    return true;
                }
            }
            return false;
        },6000);
        result["sidebarSlow"] = ok;
    }
    if (ok) {
        ok = bind("top.fast.u");
        result["editorSwitchedToFast"] = ok;
        const auto target = section->saveState().value("target").toMap();
        result["savedTarget"] = target.value("instancePath").toString();
        section->openFullViewButton()->click();
        ok = ok && QTest::qWaitFor([&] {
            auto* page = dynamic_cast<LiveInsightToolPage*>(window.tabManager->toolPage(
                "live-insight:" + liveInsightKindId(LiveInsightKind::State)));
            return page && page->contextForTest().instancePath == "top.slow.u"
                && exits(page) == QStringList{"ERR"};
        },6000);
        result["expandedStillSlow"] = ok;
    }
    QFile evidence(output+".json");
    if (!evidence.open(QIODevice::WriteOnly)) return 3;
    evidence.write(QJsonDocument(result).toJson());
    return ok ? 0 : 1;
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QStandardPaths::setTestModeEnabled(true);
    const auto args = app.arguments();
    if (!initializeUiStyleForTest()) return 2;
    if (args.size() == 4 && args[1] == "--window")
        return instanceWindowCheck(args[2],args[3]);
    if (args.size() < 5) return 2;
    const QString file = QFileInfo(args[1]).absoluteFilePath(), module = args[2], signal = args[3];
    const QString output = args[4];
    QStringList files = args.mid(5);
    QString instancePath;
    if (files.value(0) == "--instance") {
        if (files.size() < 2) return 2;
        instancePath = files.at(1);
        files.remove(0,2);
    }
    files.append(file);
    QHash<QString,QString> contents;
    for (const auto& name : files) {
        QFile source(name);
        if (!source.open(QIODevice::ReadOnly)) return 2;
        contents.insert(name,QString::fromUtf8(source.readAll()));
    }
    SlangManager compiler;
    auto symbols = compiler.extractWorkspaceSymbolRecords(files,{},{});
    int handle = 1;
    for (auto& symbol : symbols) {
        if (symbol.localHandle <= 0) symbol.localHandle = handle;
        handle = std::max(handle, symbol.localHandle + 1);
    }
    SemanticIndex index;
    index.setSnapshot(std::make_shared<SemanticIndexSnapshot>(
        SemanticIndexSnapshot::fromSymbolRecords(symbols,{},{},contents)));
    SemanticIndex::getInstance()->setSnapshot(index.snapshotToken().snapshot);
    StateTransitionTriggerService::getInstance()->setSemanticIndex(&index);
    FsmGraphService graphService(&index);
    FsmGraphQuery query;
    query.instancePath = instancePath;
    query.fileName=file;query.moduleName=module;
    const auto report=graphService.buildFsmGraph(query);
    QJsonArray graphs;
    for (const auto& graph: report.graphs) {
        QJsonArray states, edges;
        for (const auto& state:graph.stateRows) states.append(state.stateDisplayName);
        for (const auto& row:graph.transitionRows)
            edges.append(QJsonObject{{"from",row.fromStateDisplayName},{"to",row.toStateDisplayName},
                {"condition",row.conditionDisplayName},{"file",row.codeLink.fileName},
                {"line",row.codeLink.line},{"column",row.codeLink.column}});
        graphs.append(QJsonObject{{"current",graph.stateRegisterDisplayName},{"next",graph.nextStateSignalDisplayName},
            {"initial",graph.initialStateDisplayName},{"states",states},{"edges",edges}});
    }
    ApplicationThemeManager::instance().setMode(ThemeMode::Light);
    ApplicationThemeManager::instance().setAnimationsEnabled(false);
    FsmGraphService::getInstance()->setSemanticIndex(&index);
    StateTransitionGraphService::getInstance()->setSemanticIndex(&index);
    QWidget host;
    RtlInsightsPanelCoordinator panel(&host);
    auto* layout = new QVBoxLayout(&host);
    layout->addWidget(panel.dock());
    host.resize(1280,900);
    host.show();
    QTabWidget editorTabs;
    TabManager documents(&editorTabs);
    NavigationCommandCoordinator navigation(&documents,nullptr);
    QJsonArray clicks;
    panel.setSourceNavigationHandler([&](const RtlInsightSourceLocation& location) {
        const bool opened = navigation.navigateToFileAndLineAndFlash(location.fileName,location.line,location.column);
        const auto* editor = documents.getCurrentEditor();
        const auto cursor = editor ? editor->textCursor() : QTextCursor();
        clicks.append(QJsonObject{{"file",location.fileName},{"from",location.symbolName},
            {"to",location.secondarySymbolName},{"line",location.line},{"column",location.column},
            {"opened",opened},{"editorFile",editor ? editor->documentFileName() : QString()},
            {"editorLine",cursor.blockNumber()+1},{"editorColumn",cursor.positionInBlock()+1}});
        return opened;
    });
    InsightViewContext graphContext;
    graphContext.fileName = file;
    graphContext.moduleName = module;
    graphContext.instancePath = instancePath;
    panel.setGraphContext(graphContext,index.snapshotToken());
    panel.setStateViewEnabled(true);
    panel.showStateTransitionGraphForSignal(file,module,signal);
    auto* view=panel.graphView();
    if (view) view->resize(1040,670);
    const bool rendered = QTest::qWaitFor([&]{return panel.graphEdgeItemCountForTest()>0;},3000);
    QJsonObject result{{"module",module},{"signal",signal},{"platform",app.platformName()},
        {"rendered",rendered},{"reason",report.notFoundReasonDisplayName},
        {"symbolCount",symbols.size()},{"graphs",graphs},{"nodes",panel.graphNodeItemCountForTest()},
        {"edges",panel.graphEdgeItemCountForTest()},{"items",QJsonArray::fromStringList(panel.graphTextItemsForTest())}};
    EditorSemanticContext context;
    context.hierarchyInstance.instancePath = instancePath;
    context.fileName = file;
    context.moduleName = module;
    context.documentText = contents.value(file);
    const auto lines = context.documentText.split('\n');
    for (const auto& symbol : symbols) {
        if (symbol.name != signal || symbol.location.fileName != file || symbol.location.startLine <= 0) continue;
        context.cursorLine = symbol.location.startLine;
        context.lineText = lines.value(context.cursorLine-1);
        context.column = context.lineText.lastIndexOf(signal);
        break;
    }
    const auto action = SourceSymbolAction::ShowStateTransitionGraph;
    auto* service = EditorSemanticContextService::getInstance();
    const auto menu = service->sourceSymbolContextMenuState(context);
    const bool enabled = std::any_of(menu.items.cbegin(),menu.items.cend(),[action](const auto& item) {
        return item.action == action && item.enabled;
    });
    result.insert("editorMenu",enabled && service->sourceSymbolActionRequestState(action,context).available);
    result.insert("table",QJsonArray::fromStringList(panel.graphTableRowsForTest()));
#ifdef Q_OS_WIN
    QJsonArray libraries;
    for (const auto* name : {L"libzeroslack_core.dll",L"libzeroslack_semantic.dll",L"libzeroslack_documents.dll"}) {
        const auto handle = GetModuleHandleW(name);
        wchar_t path[32768];
        const DWORD size = handle ? GetModuleFileNameW(handle,path,32768) : 0;
        if (size) libraries.append(QDir::fromNativeSeparators(QString::fromWCharArray(path,size)));
    }
    result.insert("libraries",libraries);
#endif
    QDir().mkpath(QFileInfo(output).absolutePath());
    if (view && view->scene() && !view->scene()->items().isEmpty()) {
        QImage image(1040,670,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::white);
        QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
        auto bounds=view->scene()->itemsBoundingRect().adjusted(-24,-24,24,24);
        view->scene()->render(&painter,QRectF(20,20,1000,630),bounds,Qt::KeepAspectRatio);
        painter.end();
        if (!image.save(output+".png")) return 3;
        view->show();
        view->fitInView(bounds,Qt::KeepAspectRatio);
        QApplication::processEvents();
        QJsonArray labels;
        for (auto* item : view->scene()->items()) {
            if (item->data(kGraphKindRole).toString() != QStringLiteral("transition")) continue;
            const auto rect = item->data(kGraphEdgeLabelRectRole).toRectF();
            const auto point = view->mapFromScene(item->mapToScene(rect.center()));
            const auto back = item->mapFromScene(view->mapToScene(point));
            const auto before = clicks.size();
            QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,point);
            labels.append(QJsonObject{{"label",item->data(kGraphEdgeLabelRole).toString()},
                {"condition",item->data(kGraphDetailRole).toString()},{"tooltip",item->toolTip()},
                {"from",item->data(kGraphPrimaryRole).toString()},{"to",item->data(kGraphSecondaryRole).toString()},
                {"line",item->data(kGraphLineRole).toInt()},{"column",item->data(kGraphColumnRole).toInt()},
                {"delivered",clicks.size() == before+1},{"insideViewport",view->viewport()->rect().contains(point)},
                {"shapeContains",item->shape().contains(back)},{"inspector",QJsonArray::fromStringList(panel.graphInspectorRowsForTest())}});
        }
        result.insert("labels",labels);
        result.insert("clicks",clicks);
    }
    QFile json(output+".json");
    if (!json.open(QIODevice::WriteOnly)) return 3;
    json.write(QJsonDocument(result).toJson());
    return symbols.isEmpty() ? 1 : 0;
}
