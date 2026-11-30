#include "../src/simulation/simdock/core/questasession.h"
#include "../src/simulation/simdock/core/workspace.h"
#include "../src/simulation/simdock/ui/simulationeventspanel.h"
#include "../src/simulation/simdock/ui/workbench.h"
#include "applicationthememanager.h"
#include "editorinsertpaletteservice.h"
#include "mycodeeditor.h"
#include "shareddocument.h"
#include "simulationcommandplanner.h"
#include "simulationcommandservice.h"
#include "slangmanager.h"
#include "templateinputservice.h"
#include "testuistyle.h"
#include "usertemplateservice.h"
#include <QScopeGuard>
#include <QtTest>
#include <QtWidgets>
#include <thread>
#define private public
#include "globalcontrolcoordinator.h"
#include "globalcontrolpanel.h"
#include "mainwindow.h"
#include "templatemanagerdialog.h"
#undef private
#include "tabmanager.h"
#include "workspacemanager.h"
#include "workspacesessioncoordinator.h"

namespace
{
bool put(const QString &path, const QString &text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    const auto b = text.toUtf8();
    return f.open(QIODevice::WriteOnly) && f.write(b) == b.size();
}
QByteArray bytes(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
void evidence(const QString &name, const QByteArray &data)
{
    const auto root = qEnvironmentVariable("SIMDOCK_TEST_ARTIFACT_DIR");
    if (root.isEmpty())
        return;
    const auto path = QDir(root).filePath(name);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(data);
}
void screenshot(QWidget *view, const QString &name)
{
    const auto root = qEnvironmentVariable("SIMDOCK_TEST_ARTIFACT_DIR");
    if (!root.isEmpty())
        view->grab().save(QDir(root).filePath(name));
}
GlobalControlQueryContext contextFor(const QString &file, const QString &source, const QString &prefix,
                                     const QString &module = "tb")
{
    GlobalControlQueryContext c;
    c.fileName = file;
    c.documentText = source;
    c.editorAvailable = true;
    c.moduleName = module;
    c.cursorPosition = source.indexOf(prefix) + prefix.size();
    c.cursorLine = source.left(c.cursorPosition).count('\n') + 1;
    c.replacementStart = c.cursorPosition - prefix.size();
    c.replacementLength = prefix.size();
    return c;
}
SimulationCommandRequest command(const QString &file, const QString &source, const QString &prefix,
                                 const QVariantMap &config, const QStringList &files)
{
    SimulationCommandRequest r;
    r.context = contextFor(file, source, prefix);
    r.contents.insert(file, source);
    r.item.parameters = config;
    r.item.replacementStart = r.context.replacementStart;
    r.item.replacementLength = r.context.replacementLength;
    r.orderedFiles = files;
    if (!r.orderedFiles.contains(file))
        r.orderedFiles << file;
    return r;
}
QString apply(const QString &source, const SimulationCommandPlan &plan)
{
    auto text = source;
    text.replace(plan.start, plan.length, plan.text);
    return text;
}
} // namespace
class SimulationCommandRedesignTest : public QObject
{
    Q_OBJECT
  private slots:
    void runTargetPresentationAndSelectionRequest()
    {
        QTemporaryDir root;
        QVERIFY(put(root.filePath("tops.sv"), "module top_one; endmodule\nmodule top_two; endmodule\n"));
        simdock::Workbench workbench;
        workbench.openWorkspace(root.path());
        auto* run = workbench.findChild<QPushButton*>("startSimulation");
        QVERIFY(run && run->isEnabled());
        QSignalSpy select(&workbench, &simdock::Workbench::selectSimulationTargetRequested);
        run->click(); QCOMPARE(select.count(), 1);
        auto* controller = workbench.controller();
        QVERIFY(controller->selectTarget({"tops.sv", "top_one"}).isEmpty());
        QCOMPARE(run->property("simulationTarget").toString(), QString("top_one"));
        QCOMPARE(run->property("simulationAction").toString(), QString("Run"));
        QVERIFY(run->text().contains("top_one"));
        QVERIFY(controller->selectTarget({"tops.sv", "top_two"}).isEmpty());
        QVERIFY(run->accessibleName().contains("top_two"));
        QVERIFY(!run->accessibleName().contains("top_one"));
        workbench.resize(300, 140); workbench.show();
        QCoreApplication::processEvents();
        QVERIFY(run->width() <= 240);
        QVERIFY(controller->clearTarget().isEmpty());
        QCOMPARE(run->text(), QString("Run"));
        run->click(); QCOMPARE(select.count(), 2);
    }
    void storageScopeMigration()
    {
        QTemporaryDir root;
        UserTemplateService service(root.filePath("global.json"), root.filePath("workspace.json"));
        const auto file = root.filePath("tb.sv");
        UserTemplateRecord record;
        record.id = "global";
        record.description = "  User description with retained spaces  ";
        record.commandToken = record.label = "@q1";
        record.insertText = "@(posedge clk1)";
        record.command = {{"kind", "snippet"}};
        QVERIFY(service.saveRecord(record, false).valid);
        QCOMPARE(service.records().first().description, record.description);
        const auto capturedRevision = service.catalogRevision();
        record.id = "workspace";
        record.insertText = "@(posedge clk2)";
        QVERIFY(service.saveRecord(record, true).valid);
        QVERIFY(!service.saveRecord(record, true, capturedRevision).valid);
        record.id = "local";
        record.insertText = "@(posedge clk3)";
        record.command.insert("file", file);
        QVERIFY(service.saveRecord(record, true).valid);
        const auto bodyFor = [&](const QString &file)
        {
            for (const auto &r : service.recordsForFile(file, true))
                if (r.commandToken == "@q1")
                    return r.insertText;
            return QString();
        };
        QCOMPARE(bodyFor(file), QString("@(posedge clk3)"));
        QCOMPARE(bodyFor(root.filePath("other.sv")), QString("@(posedge clk2)"));
        record.id = "duplicate";
        QVERIFY(!service.saveRecord(record, true).valid);
        QVERIFY(service.deleteRecord("local", true).valid);
        QCOMPARE(bodyFor(file), QString("@(posedge clk2)"));
    }
    void realSlangInputs()
    {
        QTemporaryDir root;
        const auto file = root.filePath("tb.sv");
        const QString source =
            "module child #(parameter W=8)(input logic clock, output logic [W-1:0] out); logic [W-1:0] data; "
            "endmodule\n"
            "module tb; logic clk; logic reset; logic [7:0] local_data; typedef enum logic [1:0] {IDLE,RUN} "
            "state_t; state_t state; parameter N=8; child #(.W(8)) a(); child #(.W(16)) b(); for(genvar "
            "i=0;i<2;i++) begin:g child #(.W(i+3)) c(); end initial begin @cmd\n end endmodule\n";
        auto r = command(file, source, "@cmd", {{"kind", "snippet"}}, {file});
        r.item.insertionText = ";";
        auto plan = SimulationCommandPlanner::prepare(r);
        QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
        QVERIFY(plan.inputs);
        auto candidates = [&](QVariantMap input, QHash<QString, QString> binding = {})
        { return TemplateInputService::candidates(input, *plan.inputs, binding); };
        const auto instances = candidates({{"kind", "Instance"}});
        qInfo() << "instances" << instances.values;
        QVERIFY(instances.values.contains("tb.a"));
        QVERIFY(instances.values.contains("tb.b"));
        QVERIFY(instances.values.contains("tb.g[0].c"));
        QVERIFY(instances.values.contains("tb.g[1].c"));
        QVariantMap internal{{"kind", "Internal"}, {"scope", "instance"}, {"instanceSlot", "instance"},
                             {"minWidth", 16},     {"maxWidth", 16},      {"access", "write"}};
        QVERIFY(candidates(internal, {{"instance", "tb.a"}}).values.isEmpty());
        QVERIFY(candidates(internal, {{"instance", "tb.b"}}).values.contains("tb.b.data"));
        internal.insert("minWidth", 3);
        internal.insert("maxWidth", 3);
        QVERIFY(candidates(internal, {{"instance", "tb.g[0].c"}}).values.contains("tb.g[0].c.data"));
        QVERIFY(candidates(internal, {{"instance", "tb.g[1].c"}}).values.isEmpty());
        const auto ports = candidates(
            {{"kind", "Port"}, {"scope", "instance"}, {"instanceSlot", "instance"}, {"direction", "input"}},
            {{"instance", "tb.a"}});
        QVERIFY(ports.values.contains("tb.a.clock"));
        QVERIFY(!ports.values.contains("tb.a.out"));
        auto clocks = candidates({{"kind", "Signal"}, {"role", "Clock"}});
        QVERIFY(clocks.values.isEmpty());
        for (const auto &record : plan.inputs->snapshot->getSymbolRecords())
            if (record.name == "clk")
                plan.inputs->roles.insert(
                    TemplateInputService::roleKey(record,
                                                  record.presentation.qualifiedScopePath + '.' + record.name),
                    "Clock");
        clocks = candidates({{"kind", "Signal"}, {"role", "Clock"}});
        QVERIFY2(clocks.values.contains("clk"), qPrintable(clocks.reason));
        auto parameters = candidates({{"kind", "Parameter"}});
        QVERIFY(parameters.values.contains("N"));
        auto enums = candidates({{"kind", "Choice"}, {"enumOf", "signal"}}, {{"signal", "state"}});
        qInfo() << "enum values" << enums.values;
        QVERIFY(!enums.values.isEmpty());
        QVariantMap value{{"kind", "Value"}, {"minimum", "3"}, {"maximum", "N"}, {"integer", true}};
        QVERIFY(TemplateInputService::validate(value, "4", *plan.inputs, {}).isEmpty());
        QVERIFY(!TemplateInputService::validate(value, "9", *plan.inputs, {}).isEmpty());
        QVERIFY(!TemplateInputService::validate(value, "'x", *plan.inputs, {}).isEmpty());
    }
    void slotInteraction()
    {
        MyCodeEditor editor;
        editor.resize(800, 400);
        editor.show();
        auto context = std::make_shared<TemplateInputContext>();
        context->current = [] { return true; };
        CodeTemplateSlotList placeholders{
            {"choice", 0, 1, 1, true, {{"kind", "Choice"}, {"choices", QStringList{"A", "B"}}}, context},
            {"value", 2, 1, 2, true, {{"kind", "Value"}, {"minimum", "1"}, {"maximum", "3"}}, context}};
        QString error;
        QVERIFY2(editor.insertCompletionText("A 2", -1, 0, placeholders, &error), qPrintable(error));
        QTest::keyClick(&editor, Qt::Key_Down);
        QCOMPARE(editor.toPlainText(), QString("B 2"));
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.textCursor().selectedText(), QString("2"));
        QTest::keyClicks(&editor, "9");
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.textCursor().position(), 3);
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QTest::keyClicks(&editor, "3");
        QTest::keyClick(&editor, Qt::Key_Tab);
        QCOMPARE(editor.textCursor().selectedText(), QString("B"));
        QTest::keyClick(&editor, Qt::Key_Escape);
        QTest::keyClick(&editor, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(editor.toPlainText() != QString("B 3"));
        editor.document()->setModified(false);
    }
    void dependentSlots()
    {
        QTemporaryDir root;
        const auto file = root.filePath("tb.sv");
        const QString source = "module child; logic data; endmodule module tb; child a(); child b(); initial "
                               "begin @cmd\n end endmodule";
        auto request = command(file, source, "@cmd", {{"kind", "snippet"}}, {file});
        request.item.insertionText = ";";
        auto prepared = SimulationCommandPlanner::prepare(request);
        QVERIFY2(prepared.error.isEmpty(), qPrintable(prepared.error));
        MyCodeEditor editor;
        editor.show();
        CodeTemplateSlotList placeholders{
            {"instance", 0, 4, 1, true, {{"kind", "Instance"}}, prepared.inputs},
            {"signal",
             5,
             9,
             2,
             true,
             {{"kind", "Internal"}, {"scope", "instance"}, {"instanceSlot", "instance"}},
             prepared.inputs}};
        QString error;
        QVERIFY2(editor.insertCompletionText("tb.a tb.a.data", -1, 0, placeholders, &error),
                 qPrintable(error));
        QTest::keyClick(&editor, Qt::Key_Down);
        QCOMPARE(editor.toPlainText(), QString("tb.b "));
        QTest::keyClick(&editor, Qt::Key_Tab);
        QTest::keyClick(&editor, Qt::Key_Down);
        QCOMPARE(editor.toPlainText(), QString("tb.b tb.b.data"));
        QTest::keyClicks(&editor, "tb.a.data");
        QTest::keyClick(&editor, Qt::Key_Tab);
        QVERIFY(editor.textCursor().position() >= 5);
        QTest::keyClick(&editor, Qt::Key_Escape);
        editor.document()->setModified(false);
    }
    void valueAndHierarchyConstraints()
    {
        QTemporaryDir root;
        const auto file = root.filePath("tb.sv");
        const QString source =
            "module child; typedef enum logic [1:0] {IDLE, RUN} state_t; state_t state; "
            "logic [7:0] dynamic_data[]; logic [3:0] queue_data[$]; logic [2:0] associative_data[int]; "
            "endmodule\n"
            "module tb; child a(); for(genvar i=0;i<2;i++) begin:g child c(); end initial begin @cmd\n end "
            "endmodule";
        auto request = command(file, source, "@cmd", {{"kind", "snippet"}}, {file});
        request.item.insertionText = ";";
        auto plan = SimulationCommandPlanner::prepare(request);
        QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
        const auto arrays = TemplateInputService::candidates(
            {{"kind", "Signal"}, {"scope", "hierarchy"}, {"packedRank", 1}, {"unpackedRank", 1}},
            *plan.inputs, {});
        for (const auto *name : {"tb.a.dynamic_data", "tb.a.queue_data", "tb.a.associative_data"})
            QVERIFY2(arrays.values.contains(name), name);
        const auto scalars = TemplateInputService::candidates(
            {{"kind", "Signal"}, {"scope", "hierarchy"}, {"unpackedRank", 0}}, *plan.inputs, {});
        QVERIFY(!scalars.values.contains("tb.a.dynamic_data"));
        const QVariantMap choice{{"kind", "Choice"}, {"scope", "hierarchy"}, {"enumOf", "signal"}};
        const auto hierarchical =
            TemplateInputService::candidates(choice, *plan.inputs, {{"signal", "tb.a.state"}});
        qInfo() << hierarchical.values;
        QVERIFY(hierarchical.values.contains("tb.a.IDLE"));
        QVERIFY(hierarchical.values.contains("tb.a.RUN"));
        const auto generated =
            TemplateInputService::candidates(choice, *plan.inputs, {{"signal", "tb.g[1].c.state"}});
        QVERIFY(generated.values.contains("tb.g[1].c.IDLE"));
        const QVariantMap value{{"kind", "Value"}};
        QVERIFY2(TemplateInputService::validate(value, "\"message\"", *plan.inputs, {}).isEmpty(),
                 qPrintable(TemplateInputService::validate(value, "\"message\"", *plan.inputs, {})));
        QVERIFY(
            TemplateInputService::validate({{"kind", "Value"}, {"integer", true}}, "1.5", *plan.inputs, {})
                .size());
        QVERIFY(TemplateInputService::validate({{"kind", "Value"}, {"minWidth", 8}, {"maxWidth", 8}}, "8'hxz",
                                               *plan.inputs, {})
                    .size());
        QVERIFY(TemplateInputService::validate(
                    {{"kind", "Value"}, {"minWidth", 8}, {"maxWidth", 8}, {"known", false}}, "8'hxz",
                    *plan.inputs, {})
                    .isEmpty());
        const QVariantMap time{{"kind", "Value"}, {"unit", "ns"}, {"minimum", "1"}, {"maximum", "3"}};
        QVERIFY(TemplateInputService::validate(time, "2ns", *plan.inputs, {}).isEmpty());
        QVERIFY(!TemplateInputService::validate(time, "4ns", *plan.inputs, {}).isEmpty());
        auto event = command(file, QString(source).replace("@cmd", "@tb.a.state"), "@tb.a.state",
                             {{"kind", "snippet"}}, {file});
        event.item.insertionText = ";";
        QVERIFY(SimulationCommandPlanner::prepare(event).error.contains("event signal"));
    }
    void eventFiltersAndTheme()
    {
        QSettings().remove("simulation/events");
        simdock::SimulationEventsPanel panel;
        panel.resize(1100, 360);
        panel.show();
        panel.startRun("filters");
        simdock::SimulationEvent first;
        first.runId = "filters";
        first.timePs = "1000";
        first.level = "Info";
        first.tag = "clock";
        first.instance = "tb.a";
        first.message = "edge";
        first.sourceFile = "tb.sv";
        first.sourceLine = 7;
        auto second = first;
        second.level = "Error";
        second.tag = "data";
        second.instance = "tb.b";
        second.message = "changed";
        panel.append({first, first, second});
        auto *table = panel.findChild<QTableView *>("simulationEventTable");
        QVERIFY(table);
        QCOMPARE(table->model()->rowCount(), 3);
        auto *search = panel.findChild<QLineEdit *>("simulationEventFilter");
        search->setText("tb.b");
        QCOMPARE(table->model()->rowCount(), 1);
        search->clear();
        auto *level = panel.findChild<QComboBox *>("simulationEventLevel");
        level->setCurrentText("Error");
        QCOMPARE(table->model()->rowCount(), 1);
        level->setCurrentIndex(0);
        auto *group = panel.findChild<QComboBox *>("simulationEventGroup");
        group->setCurrentIndex(3);
        QCOMPARE(table->model()->index(0, 3).data().toString(), QString("tb.a"));
        auto *merge = panel.findChild<QCheckBox *>();
        QVERIFY(merge);
        QTest::mouseClick(merge, Qt::LeftButton);
        QCOMPARE(table->model()->rowCount(), 2);
        QSignalSpy source(&panel, &simdock::SimulationEventsPanel::sourceRequested);
        QModelIndex index = table->model()->index(0, 0);
        QVERIFY(QMetaObject::invokeMethod(table, "doubleClicked", Q_ARG(QModelIndex, index)));
        QCOMPARE(source.size(), 1);
        QCOMPARE(source.first()[1].toInt(), 7);
        ApplicationThemeManager::instance().setMode(ThemeMode::Dark);
        QTest::qWait(100);
        screenshot(&panel, "events-dark.png");
        GlobalControlPanel palette;
        GlobalControlItem symbol;
        symbol.title = "a_very_long_enumerated_signal_name_in_parameterized_instance";
        symbol.typeBadge = "enum";
        GlobalControlItem command;
        command.title = "go 2";
        palette.setItems({symbol, command});
        palette.showAt(&panel, panel.mapToGlobal(QPoint(40, 40)));
        QTest::qWait(100);
        screenshot(&palette, "completion-dark.png");
        QCOMPARE(palette.resultList->sizeHintForRow(0), palette.resultList->sizeHintForRow(1));
        palette.hide();
        ApplicationThemeManager::instance().setMode(ThemeMode::Light);
        QSettings().remove("simulation/events");
    }
    void decoderAndCapacity()
    {
        simdock::SimulationEventDecoder decoder;
        decoder.reset("run");
        const QByteArray row = "ZS_EVT_V1|1.250|Info|746167|7462|74622e7376|7|68695c6e|76:787a:686578:6e73\n";
        QVERIFY(decoder.feed(row).isEmpty());
        QVERIFY(decoder.feed("# ZS_RUN_V1|run\n").isEmpty());
        QVERIFY(decoder.feed(row.left(12)).isEmpty());
        auto events = decoder.feed(row.mid(12));
        QCOMPARE(events.size(), 1);
        QCOMPARE(events[0].values[0].value("value").toString(), QString("xz"));
        simdock::SimulationEventModel model;
        model.setCapacity(2);
        model.startRun("run");
        model.setMergeRepeats(true);
        model.append({events[0], events[0], events[0]});
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.data(model.index(0, 6)).toULongLong(), qulonglong(2));
        QCOMPARE(model.overflow(), quint64(1));
        model.startRun("next");
        model.append(events);
        QCOMPARE(model.rowCount(), 0);
    }
    void eventMemoryLimitAndMalformedInput()
    {
        simdock::SimulationEventModel model;
        model.startRun("wide");
        simdock::SimulationEvent event;
        event.runId = "wide";
        event.level = "Info";
        event.message = QString(500000, 'a');
        for (int i = 0; i < 64; ++i)
            model.append({event});
        QVERIFY(model.overflow() > 0);
        QVERIFY(model.rowCount() < 64);
        simdock::SimulationEventDecoder decoder;
        decoder.reset("bad");
        decoder.feed("ZS_RUN_V1|bad\n");
        QVERIFY(decoder.feed("ZS_EVT_V1|1|Info|746167|7462|74622e7376|1|ff|\n").isEmpty());
        QCOMPARE(decoder.rejectedRecords(), quint64(1));
    }
    void templateCatalogIsNotAPaletteEntry() {
      QTemporaryDir root;
      auto *templates = UserTemplateService::getInstance();
      const auto previousGlobal = templates->globalTemplateLocation();
      const auto previousWorkspace = templates->workspaceTemplateLocation();
      const auto restore = qScopeGuard([&] {
        templates->setGlobalTemplateFilePath(previousGlobal);
        templates->setWorkspaceTemplateFilePath(previousWorkspace);
      });
      templates->setGlobalTemplateFilePath(root.filePath("global.json"));
      templates->setWorkspaceTemplateFilePath(root.filePath("workspace.json"));
      const auto file = root.filePath("tb.sv");
      const auto package = root.filePath("user_package.sv");
      QVERIFY(put(package, "package user_package; task run(); endtask function "
                           "int value(); return 1; endfunction endpackage"));
      for (const auto &kind :
           {QString("snippet"), QString("task"), QString("function"),
            QString("print"), QString("local"), QString("legacy")}) {
        UserTemplateRecord record;
        record.id = kind;
        record.commandToken = record.label =
            kind == "legacy" ? ";;legacy" : "@user_" + kind;
        record.insertText = "$display(\"user\");";
        record.command = {
            {"kind", kind == "local" || kind == "legacy" ? "snippet" : kind}};
        if (kind == "task" || kind == "function") {
          record.insertText.clear();
          record.command.insert("symbol", kind == "task"
                                              ? "user_package::run"
                                              : "user_package::value");
          record.command.insert("sourceFile", package);
        }
        if (kind == "local")
          record.command.insert("file", file);
        QVERIFY(templates
                    ->saveRecord(record, kind == "task" || kind == "print" ||
                                             kind == "local")
                    .valid);
      }
      const auto globalBefore = bytes(templates->globalTemplateLocation());
      const auto workspaceBefore =
          bytes(templates->workspaceTemplateLocation());
      auto context = contextFor(
          file, "module tb; initial begin @user\nend endmodule", "@user");
      context.documentInstance = 23;
      context.documentTextRevision = 7;
      EditorInsertPaletteService palette;
      const auto legacyCategory = static_cast<GlobalControlCategory>(1);
      for (const auto &query : {"", "@user", "@reset", "@process", "@user_local", ";;legacy"}) {
        QVERIFY(palette.query(legacyCategory, query, context).isEmpty());
        for (const auto &item : palette.query(GlobalControlCategory::Symbols, query, context))
          QCOMPARE(item.kind, GlobalControlItemKind::Symbol);
        QVERIFY(palette.query(GlobalControlCategory::Commands, query, context).isEmpty());
      }
      const auto retained = templates->catalogForFile(file, true);
      QStringList ids;
      for (const auto &item : retained) ids << item.commandToken;
      for (const auto &kind : {"snippet", "task", "function", "print", "local"})
        QVERIFY(ids.contains("@user_" + QString(kind)));
      QCOMPARE(bytes(templates->globalTemplateLocation()), globalBefore);
      QCOMPARE(bytes(templates->workspaceTemplateLocation()), workspaceBefore);
      evidence("simulation-catalog.json",
               QJsonDocument::fromVariant(
                   QVariantMap{{"ids", ids},
                               {"legacyCategoryEmpty", true},
                               {"legacyStoragePreserved", true}})
                   .toJson());
    }
    void mainWindowPreservesTemplatesWithoutExpansion() {
      QTemporaryDir root;
      const auto file = root.filePath("tb.sv");
      const QString source =
          "module tb; logic clk1; initial begin @q1\n; end endmodule\n";
      QVERIFY(put(file, source));
      MainWindow window;
      window.resize(1100, 760);
      window.show();
      QVERIFY(window.workspaceSessionCoordinator->openWorkspace(root.path()));
      QVERIFY(window.tabManager->openFileInTab(file));
      auto *editor = window.tabManager->getCurrentEditor();
      QVERIFY(editor);
      auto *service = UserTemplateService::getInstance();
      UserTemplateRecord q;
      q.id = "q1";
      q.commandToken = q.label = "@q1";
      q.insertText = "@(posedge clk1)";
      q.command = {{"kind", "snippet"}, {"file", file}};
      QVERIFY(service->saveRecord(q, true).valid);
      QTextCursor cursor(editor->document());
      cursor.setPosition(source.indexOf("@q1") + 3);
      editor->setTextCursor(cursor);
      window.activateWindow();
      editor->setFocus();
      QTRY_VERIFY(editor->hasFocus());
      QTest::keyClick(editor, Qt::Key_Space, Qt::ControlModifier);
      QTRY_VERIFY(window.globalControlCoordinator->panel->isVisible());
      QTest::qWait(100);
      screenshot(&window, "mainwindow-prefix.png");
      screenshot(window.globalControlCoordinator->panel.get(),
                 "completion-prefix.png");
      auto *search =
          window.globalControlCoordinator->panel->findChild<QLineEdit *>(
              "globalControlSearchEdit");
      QVERIFY(search && search->hasFocus());
      auto *panel = window.globalControlCoordinator->panel.get();
      QCOMPARE(panel->category(), GlobalControlCategory::Symbols);
      panel->resetQuery("@q1");
      window.globalControlCoordinator->refreshVisibleItems();
      QVERIFY(panel->currentItems.isEmpty());
      QTest::keyClick(search, Qt::Key_Return);
      QCOMPARE(editor->toPlainText(), source);
      QTest::keyClick(search, Qt::Key_Escape);
      QCOMPARE(editor->toPlainText(), source);
      TemplateManagerDialog dialog(service,
                                   window.simulationCommands->currentRequest(),
                                   root.path(), &window);
      dialog.show();
      QTest::qWait(100);
      screenshot(&dialog, "template-manager.png");
      QVERIFY(dialog.findChild<QLineEdit *>("templateName"));
      dialog.name->setText("q2");
      dialog.body->setPlainText("@(negedge clk1)");
      auto *actions = dialog.findChild<QDialogButtonBox *>();
      QVERIFY(actions);
      QAbstractButton *saveButton = nullptr;
      for (auto *button : actions->buttons())
        if (actions->buttonRole(button) == QDialogButtonBox::AcceptRole)
          saveButton = button;
      QVERIFY(saveButton);
      QTest::mouseClick(saveButton, Qt::LeftButton);
      QVERIFY2(dialog.notice->text() == "Template saved.",
               qPrintable(dialog.notice->text()));
      dialog.reject();
      auto *eventsButton = window.findChild<QAbstractButton *>(
          "bottomPanelButton_simulationEvents");
      QVERIFY(eventsButton);
      QVERIFY(eventsButton->isVisible());
      QTest::mouseClick(eventsButton, Qt::LeftButton);
      auto *eventsPanel = window.findChild<simdock::SimulationEventsPanel *>();
      QVERIFY(eventsPanel);
      QTRY_VERIFY(eventsPanel->isVisible());
      screenshot(&window, "mainwindow-events.png");
      editor->document()->setModified(false);
      window.close();
    }
    void packageCreationAndBinding()
    {
        QTemporaryDir root;
        const auto dependency = root.filePath("dep.sv"), existing = root.filePath("mixed.sv"),
                   tb = root.filePath("tb.sv");
        QVERIFY(put(dependency, "package dep; parameter int N=7; endpackage\n"));
        QVERIFY(put(existing, "package first; parameter int N=1; endpackage\npackage actual; endpackage\n"));
        QVERIFY(put(tb, "module tb; initial begin end endmodule\n"));
        UserTemplateService service(root.filePath("global.json"), root.filePath("workspace.json"));
        SimulationCommandRequest request;
        request.context = contextFor(tb, QString::fromUtf8(bytes(tb)), "begin");
        request.orderedFiles = {dependency, existing, tb};
        request.contents = {{tb, QString::fromUtf8(bytes(tb))}};
        TemplateManagerDialog manager(&service, request, root.path());
        manager.show();
        bool newPackage = false, handled = false, binding = false;
        int dialogs = 0;
        QTimer timer;
        timer.setInterval(20);
        connect(&timer, &QTimer::timeout, this,
                [&]
                {
                    auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    if (!dialog)
                        return;
                    if (auto *picker = qobject_cast<QFileDialog *>(dialog))
                    {
                        picker->selectFile(root.filePath("extra_package.sv"));
                        QMetaObject::invokeMethod(picker, "accept");
                        return;
                    }
                    if (dialog->objectName() == "createTemplateImplementation")
                    {
                        auto *combo = dialog->findChild<QComboBox *>("implementationPackage");
                        QVERIFY(combo);
                        combo->setCurrentIndex(newPackage ? 0
                                                          : combo->findText("actual", Qt::MatchStartsWith));
                        QVERIFY(combo->currentIndex() >= 0);
                        auto *name = dialog->findChild<QLineEdit *>("implementationPackageName");
                        name->setText("extra_package");
                        dialog->findChild<QPlainTextEdit *>("implementationCode")
                            ->setPlainText(newPackage ? "task automatic ping(); $display(\"ping\"); endtask"
                                                      : "function automatic int answer(input int value); "
                                                        "return dep::N+value; endfunction");
                        handled = true;
                        ++dialogs;
                        dialog->accept();
                        return;
                    }
                    if (binding && dialog->windowTitle() == "Bind declaration")
                    {
                        auto *combo = dialog->findChild<QComboBox *>();
                        QVERIFY(combo);
                        const auto index = combo->findText("actual::answer", Qt::MatchStartsWith);
                        QVERIFY(index >= 0);
                        combo->setCurrentIndex(index);
                        dialog->accept();
                    }
                });
        timer.start();
        manager.createImplementation();
        QTRY_VERIFY_WITH_TIMEOUT(bytes(existing).contains("function automatic int answer"), 10000);
        QVERIFY(handled);
        QVERIFY(bytes(existing).startsWith("package first; parameter int N=1; endpackage\n"));
        binding = true;
        manager.bindCallable();
        QTRY_COMPARE_WITH_TIMEOUT(manager.symbol->text(), QString("actual::answer"), 10000);
        binding = false;
        QTimer::singleShot(0, &manager,
                           [&]
                           {
                               auto *constraints = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                               QVERIFY(constraints && constraints->windowTitle() == "Input constraints");
                               screenshot(constraints, "input-constraints.png");
                               constraints->accept();
                           });
        manager.configureInput(0);
        QCOMPARE(manager.kind->currentText(), QString("function"));
        QCOMPARE(manager.selected.command.value("sourceFile").toString(), existing);
        newPackage = true;
        manager.createImplementation();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(root.filePath("extra_package.sv")), 10000);
        QVERIFY(bytes(root.filePath("extra_package.sv")).contains("package extra_package;"));
        QCOMPARE(dialogs, 2);
        timer.stop();
        manager.selected.label = "User display title";
        manager.name->setText("answer");
        manager.aliases->setText("my answer, 用户别名");
        manager.save();
        QCOMPARE(manager.notice->text(), QString("Template saved."));
        const auto saved = service.recordsForFile(tb, true);
        bool found = false;
        for (const auto &record : saved)
            if (record.commandToken == "@answer")
            {
                found = true;
                QCOMPARE(record.label, QString("User display title"));
                QVERIFY(record.command.value("aliases").toStringList().contains("用户别名"));
                QCOMPARE(record.command.value("sourceFile").toString(), existing);
            }
        QVERIFY(found);
        manager.reject();
    }
    void builtinDriverPlans()
    {
        QTemporaryDir root;
        QStringList files;
        const auto error = SimulationCommandService::materializeSupport(root.path(), "driver", &files);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto file = root.filePath("tb.sv");
        for (const auto &builtin : UserTemplateService::simulationBuiltins())
        {
            if (builtin.command.value("kind") != "driver")
                continue;
            const QString source =
                "module tb; timeunit 1ns; timeprecision 1ps; logic clk=0; logic rst=0; logic [7:0] data=0; "
                "always #1ns clk=~clk; initial begin @cmd\n end endmodule\n";
            auto config = builtin.command;
            config.insert(
                "inputs",
                QVariantMap{
                    {"signal", QVariantMap{{"kind", "Signal"},
                                           {"access", "write"},
                                           {"default", builtin.commandToken == "@reset" ? "rst" : "data"}}},
                    {"clock", QVariantMap{{"kind", "Signal"}, {"role", "Clock"}, {"default", "clk"}}}});
            auto r = command(file, source, "@cmd", config, files);
            const auto result = SimulationCommandPlanner::prepare(r);
            QVERIFY2(result.error.isEmpty(), qPrintable(builtin.commandToken + ": " + result.error));
            QVERIFY(result.text.contains("class simulation_driver_"));
            QVERIFY(!result.placeholders.isEmpty());
            auto generated = apply(source, result);
            const auto beforeEnd = generated.lastIndexOf("end\n end endmodule");
            QVERIFY(beforeEnd >= 0);
            generated.insert(beforeEnd,
                             "if (status != tb_signal_package::TB_OK) $fatal(1, \"driver failed\");\n");
            QVERIFY(put(file, generated));
            evidence("drivers/" + builtin.commandToken.mid(1) + ".sv", generated.toUtf8());
            auto project = simdock::newProject(builtin.commandToken);
            for (const auto &path : files)
                project.sources << QDir(root.path()).relativeFilePath(path);
            project.sources << "tb.sv";
            project.tbFile = "tb.sv";
            project.tbName = "tb";
            project.durationNs = 200;
            simdock::QuestaSession session;
            QSignalSpy finished(&session, &simdock::QuestaSession::finished);
            QString log, runError;
            connect(&session, &simdock::QuestaSession::logText, this, [&](const auto &text) { log += text; });
            const auto executable = qEnvironmentVariable("SIMDOCK_TEST_QUESTA");
            QVERIFY(!executable.isEmpty());
            QVERIFY2(session.start(executable, root.path(), project, &runError), qPrintable(runError));
            QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 90000);
            evidence("drivers/" + builtin.commandToken.mid(1) + ".log", log.toUtf8());
            QVERIFY2(finished.first()[0].toBool(), qPrintable(log));
            session.stop();
            QTRY_VERIFY_WITH_TIMEOUT(!session.alive(), 10000);
        }
    }
    void actualQuestaEventsAndCalls()
    {
        const auto executable = qEnvironmentVariable("SIMDOCK_TEST_QUESTA");
        QVERIFY2(!executable.isEmpty(), "Real Questa is required for this test.");
        QTemporaryDir root;
        QStringList support;
        auto error = SimulationCommandService::materializeSupport(root.path(), "print", &support);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto package = root.filePath("user_package.sv");
        QVERIFY(put(package,
                    "package user_package; task automatic delay_value(input int n); #1ns; endtask function "
                    "automatic int plus_one(input int x); return x+1; endfunction endpackage\n"));
        const auto file = root.filePath("tb.sv");
        QString source = "module tb; timeunit 1ns; timeprecision 1ps; logic [3:0] data=4'b10xz; int answer; "
                         "initial begin\n@task\nanswer=@function;\n#print\nfor(int i=0;i<25020;i++) begin "
                         "#1ps; #repeat_print end\n#2ns; end endmodule\n";
        auto r = command(file, source, "@task",
                         {{"kind", "task"}, {"symbol", "user_package::delay_value"}, {"sourceFile", package}},
                         support + QStringList{package});
        auto task = SimulationCommandPlanner::prepare(r);
        QVERIFY2(task.error.isEmpty(), qPrintable(task.error));
        source = apply(source, task);
        r = command(file, source, "@function",
                    {{"kind", "function"}, {"symbol", "user_package::plus_one"}, {"sourceFile", package}},
                    support + QStringList{package});
        auto function = SimulationCommandPlanner::prepare(r);
        QVERIFY2(function.error.isEmpty(), qPrintable(function.error));
        source = apply(source, function);
        QVariantMap preset{
            {"level", "Error"},
            {"tag", "tag|comma,"},
            {"message", "line one\nline two \"quote\" \\ slash"},
            {"condition", "answer==1"},
            {"fields",
             QVariantList{QVariantMap{
                 {"name", "data"}, {"expression", "data"}, {"radix", "binary"}, {"unit", "bits"}}}}};
        r = command(file, source, "#print", {{"kind", "print"}, {"print", preset}},
                    support + QStringList{package});
        auto event = SimulationCommandPlanner::prepare(r);
        QVERIFY2(event.error.isEmpty(), qPrintable(event.error));
        source = apply(source, event);
        preset.insert("level", "Info");
        preset.insert("message", "repeat");
        preset.remove("condition");
        r = command(file, source, "#repeat_print", {{"kind", "print"}, {"print", preset}},
                    support + QStringList{package});
        event = SimulationCommandPlanner::prepare(r);
        QVERIFY2(event.error.isEmpty(), qPrintable(event.error));
        source = apply(source, event);
        QVERIFY(put(file, source));
        evidence("questa/generated-tb.sv", source.toUtf8());
        auto project = simdock::newProject("Structured events");
        for (const auto &path : support)
            project.sources << QDir(root.path()).relativeFilePath(path);
        project.sources << "user_package.sv" << "tb.sv";
        project.tbFile = "tb.sv";
        project.tbName = "tb";
        project.durationNs = 100;
        simdock::QuestaSession session;
        QSignalSpy finished(&session, &simdock::QuestaSession::finished);
        QString log;
        QList<simdock::SimulationEvent> events;
        simdock::SimulationEventsPanel panel;
        panel.resize(1150, 480);
        panel.show();
        connect(&session, &simdock::QuestaSession::logText, this,
                [&](const QString &value) { log += value; });
        connect(&session, &simdock::QuestaSession::eventRunStarted, &panel,
                &simdock::SimulationEventsPanel::startRun);
        connect(&session, &simdock::QuestaSession::eventsReady, this,
                [&](const auto &batch)
                {
                    events += batch;
                    panel.append(batch);
                });
        connect(&session, &simdock::QuestaSession::eventRunCleared, &panel, [&] { panel.startRun({}); });
        QVERIFY2(session.start(executable, root.path(), project, &error), qPrintable(error));
        QTRY_VERIFY2_WITH_TIMEOUT(!finished.isEmpty(), qPrintable(log), 90000);
        evidence("questa/host.log", log.toUtf8());
        QVERIFY2(finished.first()[0].toBool(), qPrintable(log));
        QCOMPARE(events.size(), 25021);
        QCOMPARE(events.first().level, QString("Error"));
        QCOMPARE(events.first().timePs, QString("1000.000"));
        QCOMPARE(events.first().instance, QString("tb"));
        QCOMPARE(events.first().values[0].value("value").toString(), QString("10xz"));
        QCOMPARE(events.first().message, QString("line one\nline two \"quote\" \\ slash"));
        QVERIFY(events.first().sourceFile.endsWith("tb.sv"));
        QVERIFY(events.first().sourceLine > 0);
        QCOMPARE(panel.eventModel()->rowCount(), 20000);
        QCOMPARE(panel.eventModel()->overflow(), quint64(5021));
        screenshot(&panel, "simulation-events.png");
        const auto oldRun = events.first().runId;
        finished.clear();
        events.clear();
        QVERIFY2(session.start(executable, root.path(), project, &error), qPrintable(error));
        QCOMPARE(panel.eventModel()->rowCount(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 90000);
        QVERIFY(!events.isEmpty());
        QVERIFY(events.first().runId != oldRun);
        session.stop();
        QTRY_VERIFY_WITH_TIMEOUT(!session.alive(), 10000);
        QCOMPARE(panel.eventModel()->rowCount(), 0);
    }
};
int main(int argc, char **argv)
{
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QCoreApplication::setOrganizationName("ZeroSlackCommandRedesignTest");
    QCoreApplication::setApplicationName("ZeroSlackCommandRedesignTest");
    QTemporaryDir profile;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, profile.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, profile.path());
    qputenv("ZEROSLACK_SIMDOCK_LEGACY_SETTINGS_PATH", profile.filePath("legacy.ini").toUtf8());
    UserTemplateService::getInstance()->setGlobalTemplateFilePath(profile.filePath("templates.json"));
    if (!initializeUiStyleForTest())
        return 2;
    ApplicationThemeManager::instance().setAnimationsEnabled(false);
    ApplicationThemeManager::instance().applyToApplication();
    SimulationCommandRedesignTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "simulation_command_redesign_test.moc"
