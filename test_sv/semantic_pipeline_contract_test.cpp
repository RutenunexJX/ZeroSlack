#include <QtWidgets>
#include <QtTest>
#include <atomic>
#include <cstdio>
#include <thread>
#include <QtEndian>
#define private public
#include "symbolanalyzer.h"
#undef private
#include "semanticindexsnapshot.h"
#include "semanticanalysisinput.h"
#include "incrementalsemanticanalysisworker.h"
#include "semanticsourceremap.h"
#include "slangmanager.h"
#include <zeroslack/text/pathcase.h>
#include "workspacemanager.h"
#include "workspaceconfigurationservice.h"
#include "tsdocument.h"
#include "projectmodel.h"
#include <zeroslack/semantic/semanticworkspacecache.h>
#include <zeroslack/semantic/hierarchyservice.h>
#include <zeroslack/semantic/fsmgraphservice.h>
#include <zeroslack/semantic/signaltraceservice.h>

namespace {
int checks = 0, failures = 0;
void expect(const char* name, bool ok) { ++checks; failures += !ok; std::printf("[%s] %s\n",ok?"PASS":"FAIL",name); }
bool waitFor(const std::function<bool()>& fn, int timeout=10000) {
 QElapsedTimer timer;timer.start();while(timer.elapsed()<timeout){QCoreApplication::processEvents(QEventLoop::AllEvents,10);if(fn())return true;QTest::qWait(2);}return fn();
}
bool write(const QString& path,const QString& text){QDir().mkpath(QFileInfo(path).absolutePath());QFile f(path);return f.open(QIODevice::WriteOnly)&&f.write(text.toUtf8())==text.toUtf8().size();}
QString read(const QString& path){QFile f(path);if(!f.open(QIODevice::ReadOnly))return {};return QString::fromUtf8(f.readAll());}
bool symbol(const char* name){return !SemanticIndex::getInstance()->getSymbolRecordsByName(QString::fromLatin1(name)).isEmpty();}
void concurrentSourceReplacement(const QString& root) {
 const QString file=root+"/共享 source.sv", moved=root+"/renamed.sv";
 expect("concurrent source fixture created",write(file,"module shared;\n//"+QString(1024*1024,'x')+"\nendmodule\n"));
 std::atomic_bool stop=false;std::atomic_int reads=0;
 std::thread reader([&] {
  while(!stop.load()) { SemanticAnalysisRequest request;SemanticInputCapture capture(request);capture.source(file);++reads; }
 });
 const bool started=waitFor([&]{return reads.load()>0;});bool renamed=started;
 for(int i=0;i<256&&renamed;++i) { renamed=QFile::rename(file,moved)&&QFile::rename(moved,file);QThread::yieldCurrentThread(); }
 stop=true;reader.join();
 expect("background semantic capture never blocks source rename or replacement",started&&renamed&&reads.load()>0);
 expect("source stays readable after concurrent replacement",QFileInfo::exists(file)&&read(file).startsWith("module shared;"));
}

void caseDiagnosticPair(const QString& upper, const QString& lower)
{
    const QString upperText = "module upper; logic y;\nassign y = missing_upper;\nendmodule\n";
    const QString lowerText = "module lower; logic y;\n\n    assign y = missing_lower;\nendmodule\n";
    expect("case fixture writes distinct disk contents", write(upper, upperText) && write(lower, lowerText)
           && read(upper) == upperText && read(lower) == lowerText);
    const QString upperKey = SemanticInputCapture::pathKey(upper);
    const QString lowerKey = SemanticInputCapture::pathKey(lower);
    expect("capture keys separate the file pair", upperKey != lowerKey);
    for (const bool overlay : {false, true}) {
        SemanticAnalysisRequest request;
        request.project.systemVerilogFiles = {upper, lower};
        request.documentRevisions = {{upper, 11}, {lower, 22}};
        if (overlay) {
            expect("overlay fixture removes only its own disk source", QFile::remove(lower) && QFileInfo::exists(upper));
            request.sourceOverrides.insert(lower, lowerText);
        }
        SemanticInputCapture input(request);
        SlangManager manager;
        const auto output = manager.analyzeCapturedWorkspace(input, {upper, lower}, {}, {}, {}, {}, {false, true, false});
        const auto state = input.seal();
        if (!overlay) {
            const auto fingerprint = state->fingerprint();
            expect("persistent input fingerprints reopen both disk sources independently",
                   fingerprint.sources.size() == 2 && SemanticInputCapture::matchesFingerprint(fingerprint, request.project)
                   && write(lower, lowerText + "// changed\n") && !SemanticInputCapture::matchesFingerprint(fingerprint, request.project));
        }
        expect("capture retains separate source bytes and editor revisions",
               state->sources.value(upperKey).text == upperText && state->sources.value(lowerKey).text == lowerText
               && state->sources.value(lowerKey).overridden == overlay && !state->sources.value(upperKey).overridden
               && state->documentRevisions.value(upperKey) == 11 && state->documentRevisions.value(lowerKey) == 22);
        const auto snapshot = SemanticIndexSnapshot::fromSymbolRecords({}, {}, output.diagnostics, input.contents())
                                  .withDiagnosticDisplayLimit(10);
        for (const bool first : {true, false}) {
            const auto path = first ? upper : lower;
            const auto token = first ? QStringLiteral("missing_upper") : QStringLiteral("missing_lower");
            const auto diagnostics = snapshot.getDiagnostics(path);
            const auto found = std::find_if(diagnostics.cbegin(), diagnostics.cend(),
                [&](const auto& d) { return d.message.contains(token); });
            const bool located = found != diagnostics.cend() && found->fileName == path
                && found->line == (first ? 2 : 3) && found->column == (first ? 12 : 16);
            expect("Slang diagnostic belongs to the matching index file, line and column",
                   output.error.isEmpty() && located && diagnostics.size() == 1);
            if (found != diagnostics.cend())
                std::printf("case diagnostic %s %s:%d:%d %s\n", overlay ? "overlay" : "disk",
                            qPrintable(found->fileName), found->line, found->column, qPrintable(found->message));
        }
    }
}

void caseSensitiveWorkspace(const QString& root)
{
    const QString upper = root + "/Unit.sv", lower = root + "/unit.sv";
    expect("case-sensitive workspace has two physical design sources",
           write(upper, "module upper_ws; logic y;\nassign y = missing_upper;\n"
                        "logic [7:0] v; wire [2:0] part = v[2:0];\nendmodule\n")
           && write(lower, "module lower_ws; logic y;\n\n    assign y = missing_lower;\n"
                           "logic [7:0] v; wire [4:0] part = v[4:0];\nendmodule\n"));
    WorkspaceConfiguration config;
    config.workspaceRoot = root;
    config.fileExtensions = {".sv"};
    QString error;
    const auto discovered = WorkspaceConfigurationService::discoverSourceFiles(config, &error);
    ProjectModel model;
    model.setWorkspaceState(root, discovered);
    SemanticAnalysisRequest request;
    request.project = model.snapshot();
    request.reason = SemanticAnalysisReason::WorkspaceOpen;
    request.changedFiles = request.project.systemVerilogFiles;
    request.generation = 1;
    expect("workspace discovery and project publication retain both physical spellings",
           error.isEmpty() && discovered.size() == 2 && request.changedFiles.size() == 2
           && request.changedFiles.contains(upper) && request.changedFiles.contains(lower));
    const auto matches = [&](const std::shared_ptr<const SemanticIndexSnapshot>& snapshot) {
        if (!snapshot) return false;
        const auto a = snapshot->getDiagnostics(upper), b = snapshot->getDiagnostics(lower);
        SemanticIndex index;
        index.setSnapshot(snapshot);
        HierarchyService hierarchy(&index);
        for (const auto& file : {upper, lower}) {
            const auto records = snapshot->getSymbolRecordsByName("y", file);
            if (records.size() != 1) return false;
            const auto& signal = records.front();
            const auto rebound = snapshot->getSymbolRecordByStableKey(signal.stableKey);
            if (signal.stableKey.fileName != SemanticInputCapture::pathKey(file)
                || rebound.location.fileName != file || rebound.localHandle != signal.localHandle)
                return false;
            const auto roots = hierarchy.automaticDesignHierarchy({file}).rootModules;
            const QStringList expected{file == upper ? "upper_ws" : "lower_ws"};
            if (roots != expected || hierarchy.inferDesignTopModules({file}) != expected) return false;
        }
        return !snapshot->getSymbolRecordsByName("upper_ws", upper).isEmpty()
            && !snapshot->getSymbolRecordsByName("lower_ws", lower).isEmpty()
            && snapshot->getSymbolRecordsByName("upper_ws", lower).isEmpty()
            && a.size() == 1 && b.size() == 1
            && a.front().line == 2 && a.front().column == 12 && a.front().message.contains("missing_upper")
            && b.front().line == 3 && b.front().column == 16 && b.front().message.contains("missing_lower");
    };
    auto cold = IncrementalSemanticAnalysisWorker::analyze(request, {}, {}, {});
    const auto factsMatch = [&](const std::shared_ptr<EffectiveValueService::PreparedFactsState>& state) {
        for (const auto& file : {upper, lower}) {
            const auto facts = EffectiveValueService::capturedFacts(state, file, read(file));
            const QString width = file == upper ? QStringLiteral("3") : QStringLiteral("5");
            const auto found = std::find_if(facts.cbegin(), facts.cend(), [&](const auto& fact) {
                return fact.kind == EffectiveValueFactKind::PartSelectWidth
                    && SemanticInputCapture::pathKey(fact.fileName) == SemanticInputCapture::pathKey(file)
                    && fact.bitWidthText == width;
            });
            if (found == facts.cend()) {
                std::printf("missing %s-bit part select in %s (%lld collected facts)\n",
                            qPrintable(width), qPrintable(file), static_cast<long long>(facts.size()));
                return false;
            }
        }
        return true;
    };
    expect("cold workspace keeps distinct stable keys, symbols and diagnostic anchors", cold.slangInvoked && matches(cold.preparedSnapshot));
    if (!cold.preparedSnapshot) return;
    PublishedWorkspaceSemanticState state;
    state.project = request.project;
    state.policy = request.runtimePolicy;
    state.snapshot = cold.preparedSnapshot;
    state.input = cold.input;
    state.facts = EffectiveValueService::prepareDocumentFactsState(
        std::move(cold.effectiveFactsByFile), cold.preparedSnapshot->fileContentsView(),
        cold.effectiveContentFingerprintsByFile, cold.documentRevisionsByFile, cold.analysisRevision);
    expect("cold workspace keeps distinct part-select widths for both physical sources", factsMatch(state.facts));
    state.dependencyGraph = cold.dependencyGraph;
    expect("case-sensitive publication saves to the workspace cache", SemanticWorkspaceCache::store(state, {}));
    const auto reopened = SemanticWorkspaceCache::restore(request, {});
    expect("case-sensitive workspace reopens from disk cache without recompiling",
           reopened && reopened->persistentCacheHit && !reopened->slangInvoked);
    if (reopened) {
        expect("reopened cache keeps both sets of stable keys, symbols and diagnostic anchors", matches(reopened->preparedSnapshot));
        expect("reopened cache retains file-specific part-select widths", factsMatch(reopened->preparedEffectiveFactsState));
    }
}

void caseSensitiveInputs(const QString& root)
{
    QDir().mkpath(root);
    static int probes = 0;
    PathCase::DirectoryModes policy([](const QString& parent) -> std::optional<bool> {
        ++probes;
        if (parent.endsWith("/Absent")) return std::nullopt;
        return parent.endsWith("/Sensitive", Qt::CaseInsensitive);
    });
    expect("directory flag governs the following component, including intermediate siblings",
           policy.key("C:/Sensitive/Unit/Foo.sv") == "c:/sensitive/Unit/foo.sv"
           && policy.key("c:/Sensitive/unit/Foo.sv") == "c:/sensitive/unit/foo.sv"
           && policy.key("C:/Sensitive/Unit.sv") != policy.key("c:/sensitive/unit.sv"));
    expect("missing overlay directories inherit the nearest observable ancestor mode",
           policy.key("C:/Sensitive/Absent/Foo.sv") == "c:/sensitive/Absent/Foo.sv");
    expect("UNC share names and ordinary insensitive aliases have consistent keys",
           policy.key("//Server/Share/Sensitive/HDL.sv") == "//server/share/sensitive/HDL.sv"
           && policy.key("C:/Ordinary/HDL.sv") == policy.key("c:/ordinary/hdl.sv"));
    const int before = probes;
    QElapsedTimer keyTimer;
    keyTimer.start();
    for (int i = 0; i != 10000; ++i)
        policy.key(i % 2 ? "C:/Sensitive/Unit/Foo.sv" : "C:/Sensitive/Unit/Bar.sv");
    expect("repeated inputs under the same directories reuse observed flags", probes == before);
    std::printf("case-key batch: 10000 keys, %d additional directory probes, %lld us\n",
                probes - before, static_cast<long long>(keyTimer.nsecsElapsed() / 1000));
    // These buffers have no disk counterparts. Only the directory-attribute
    // probe is substituted; capture, SourceManager and Slang run normally.
    const QString upper = root + "/Sensitive/Unit.sv", lower = root + "/Sensitive/unit.sv";
    SemanticAnalysisRequest virtualRequest;
    virtualRequest.sourceOverrides = {
        {upper, "module upper; logic y;\nassign y = missing_upper;\nendmodule\n"},
        {lower, "module lower; logic y;\n\n    assign y = missing_lower;\nendmodule\n"}};
    virtualRequest.documentRevisions = {{upper, 31}, {lower, 47}};
    SemanticInputCapture virtualInput(virtualRequest, [&](const QString& file) { return policy.key(file); });
    SlangManager manager;
    const auto virtualResult = manager.analyzeCapturedWorkspace(virtualInput, {upper, lower}, {}, {}, {}, {}, {false, true, false});
    const auto virtualState = virtualInput.seal();
    expect("same-spelling overlays under a case-sensitive policy retain their own text and revision",
           virtualState->sources.size() == 2 && virtualState->documentRevisions.value(policy.key(upper)) == 31
           && virtualState->documentRevisions.value(policy.key(lower)) == 47
           && virtualState->sources.value(policy.key(upper)).text == virtualRequest.sourceOverrides.value(upper)
           && virtualState->sources.value(policy.key(lower)).text == virtualRequest.sourceOverrides.value(lower));
    expect("Slang emits both case-only in-memory overlay errors", virtualResult.error.isEmpty() && virtualResult.diagnostics.size() == 2);
    for (const auto& path : {upper, lower}) {
        const bool first = path == upper;
        const auto found = std::find_if(virtualResult.diagnostics.cbegin(), virtualResult.diagnostics.cend(),
                                       [&](const auto& item) { return item.fileName == path; });
        expect("each case-only overlay diagnostic points to its own identifier, file, line and column",
               found != virtualResult.diagnostics.cend() && found->message.contains(first ? "missing_upper" : "missing_lower")
               && found->line == (first ? 2 : 3) && found->column == (first ? 12 : 16));
        if (found != virtualResult.diagnostics.cend())
            std::printf("virtual directory mode, Slang diagnostic %s:%d:%d %s\n",
                        qPrintable(found->fileName), found->line, found->column, qPrintable(found->message));
    }
#ifdef Q_OS_WIN
    const bool sensitive = PathCase::directoryMode(root).value_or(false);
#else
    const bool sensitive = true;
#endif
    if (sensitive) {
        caseDiagnosticPair(root + "/Unit.sv", root + "/unit.sv");
        caseDiagnosticPair(root + "/Dir/top.sv", root + "/dir/top.sv");
        caseSensitiveWorkspace(root + "/workspace");
    } else {
        const auto file = root + "/Mixed.sv", alias = root + "/mIxEd.Sv";
        expect("ordinary Windows spelling aliases resolve to the same real semantic input",
               write(file, "module mixed; endmodule\n") && SemanticInputCapture::pathKey(file) == SemanticInputCapture::pathKey(alias)
               && read(alias) == read(file));
        std::printf("[SKIP] native case-only file and directory pairs: directory flag disabled at %s\n", qPrintable(root));
        caseDiagnosticPair(root + "/Upper.sv", root + "/lower_source.sv");
    }
}
struct Harness {
 SymbolAnalyzer analyzer; quint64 generation=1000, terminal=0; bool committed=false, slang=false;QString error;
 Harness(){
  QObject::connect(&analyzer,&SymbolAnalyzer::semanticAnalysisCommitted,[this](const auto&r,const auto&){terminal=r.generation;committed=true;});
  QObject::connect(&analyzer,&SymbolAnalyzer::semanticAnalysisFailed,[this](const auto&r,const auto&e){terminal=r.generation;committed=false;error=e;});
  QObject::connect(&analyzer,&SymbolAnalyzer::semanticAnalysisDropped,[this](const auto&r,auto){terminal=r.generation;committed=false;});
  QObject::connect(&analyzer,&SymbolAnalyzer::semanticAnalysisTelemetry,[this](const auto&t){if(t.stage==SemanticAnalysisStage::Worker)slang=t.slangInvoked;});
 }
 bool run(const ProjectSnapshot& project, const QHash<QString,QString>& overrides={}, SemanticAnalysisReason reason=SemanticAnalysisReason::WorkspaceOpen,const QString& file={}) {
  SemanticAnalysisRequest r;r.generation=++generation;r.project=project;r.reason=reason;r.sourceOverrides=overrides;r.triggerFile=file;
  r.changedFiles=file.isEmpty()?project.systemVerilogFiles:QStringList{file};r.impactHint=reason==SemanticAnalysisReason::WorkspaceOpen?SemanticChangeImpact::WorkspaceConfig:SemanticChangeImpact::Unknown;
  r.runtimePolicy.maxDiagnostics=2;if(!file.isEmpty())r.documentRevisions.insert(file,generation);committed=false;slang=false;error.clear();
  analyzer.startSemanticAnalysisAsync(r);
  bool ready=waitFor([&]{return terminal==generation&&!analyzer.hasWorkspaceAnalysisInFlight();});
  if(!error.isEmpty())std::printf("semantic error: %s\n",qPrintable(error));
  return ready&&committed;
 }
};
ProjectSnapshot single(const QString& root, const QString& name){ProjectSnapshot p;p.workspaceRoot=root;p.systemVerilogFiles={QDir(root).filePath(name+".sv")};p.allFiles=p.systemVerilogFiles;p.includeDirs={root};write(p.systemVerilogFiles.first(),"module "+name+"; logic data; endmodule\n");return p;}
void indexFileProgress(const QString& root) {
    auto project = single(root, "first");
    project.sourceDiscoveryComplete = true;
    const QString second = root + "/second.sv";
    write(second, "module second(input wire a, output wire y); assign y=a; endmodule\n");
    project.systemVerilogFiles.append(second);
    project.allFiles = project.systemVerilogFiles;
    SemanticAnalysisRequest request;
    request.project = project;
    request.generation = 1;
    request.reason = SemanticAnalysisReason::WorkspaceOpen;
    request.changedFiles = project.systemVerilogFiles;
    request.impactHint = SemanticChangeImpact::WorkspaceConfig;
    for (const bool stopAfterFirst : {false, true}) {
        bool cancelled = false;
        QList<QPair<int, int>> counts;
        const auto result = IncrementalSemanticAnalysisWorker::analyze(
            request, {}, {}, [&] { return cancelled; }, {}, {}, {}, {}, [&](int done, int total) {
                counts.append({done, total});
                if (stopAfterFirst && done == 1) cancelled = true;
            });
        if (stopAfterFirst) {
            expect("cancelled file indexing never reports unprocessed files",
                   result.cancelled && !result.preparedSnapshot && counts == QList<QPair<int,int>>{{0,2},{1,2}});
        } else {
            expect("file count advances as individual index shards finish",
                   result.preparedSnapshot && counts == QList<QPair<int,int>>{{0,2},{1,2},{2,2}});
        }
    }
}
void tracePublication(const QString& root) {
 for (const QString mode : {QStringLiteral("commit"),QStringLiteral("edit"),QStringLiteral("cancel")}) {
  Harness h;
  const auto projectRoot=root+"/"+mode;
  auto project=single(projectRoot,"top");project.sourceDiscoveryComplete=true;
  const QString file=project.systemVerilogFiles.first();
  write(file,"module top(input wire a, output wire y);assign y=a;endmodule\n");
  std::shared_ptr<WorkspaceSignalTracePreview> observed;
  bool delivered=false,isolated=false,invalidated=false;
  std::atomic_bool armed=false;
  h.analyzer.setWorkspaceWorkerStartGateForTesting([&](const auto& cancelled) {
   while (!armed.load() && !cancelled()) QThread::msleep(1);
  });
  QObject::connect(&h.analyzer,&SymbolAnalyzer::workspaceSignalTraceChanged,[&] {
   const auto preview=h.analyzer.workspaceTracePreview(project);
   if (!preview) return;
   observed=preview;
   if (!preview->isReady()) {
    preview->request(file,"a");armed.store(true);return;
   }
   delivered=true;
   auto other=project;other.workspaceRoot=projectRoot+"/different";
   isolated=!h.analyzer.workspaceTracePreview(other);
   if(mode=="edit") {
    h.analyzer.invalidateDesignSource(file);
    invalidated=!preview->request(file,"a").isValid();
   } else if (mode=="cancel") {
    h.analyzer.expireWorkspaceAnalysis();
    invalidated=!preview->request(file,"a").isValid();
   }
  });
  const bool committed=h.run(project);
  expect("trace-only consumer receives scoped results for the current workspace",delivered && isolated);
  expect("source edits and cancellation immediately invalidate outstanding preview handles",mode=="commit" || invalidated);
  expect("full publication and cancellation retire the scoped handle",observed && !observed->isReady()
         && committed==(mode!="cancel"));
 }
}
void retainedInputs(const QString& root){
 auto a=single(root+"/a","a");auto b=single(root+"/b","b");Harness h;
 expect("cold A commits",h.run(a)&&h.slang);const auto original=SemanticIndex::getInstance()->snapshot();
 h.analyzer.clearSemanticIndex();expect("cold B commits",h.run(b)&&h.slang);
 h.analyzer.clearSemanticIndex();expect("A revisit reuses complete immutable analysis",h.run(a)&&!h.slang&&SemanticIndex::getInstance()->snapshot()->symbolRecordCount()==original->symbolRecordCount());
 h.analyzer.forgetWorkspace(a.workspaceRoot);h.analyzer.clearSemanticIndex();
 expect("closing active A retains B reuse",h.run(b)&&!h.slang);
 expect("external source mutation written",write(b.systemVerilogFiles.first(),"module b; logic fresh; endmodule\n"));
 h.analyzer.clearSemanticIndex();expect("external content invalidates retained state",h.run(b)&&h.slang&&symbol("fresh"));
 auto flags=b;flags.defines.insert("ACTIVE_FLAG","1");write(b.systemVerilogFiles.first(),"module b;\n`ifdef ACTIVE_FLAG\nlogic defined_value;\n`else\nlogic default_value;\n`endif\nendmodule\n");
 expect("complete configuration participates in retained identity",h.run(flags)&&h.slang&&symbol("defined_value")&&!symbol("default_value"));
 expect("removing a define invalidates retained identity",h.run(b)&&h.slang&&symbol("default_value")&&!symbol("defined_value"));
 for(int i=0;i<4;++i){auto p=single(root+QString("/evict%1").arg(i),QString("cache_%1").arg(i));h.analyzer.clearSemanticIndex();expect("capacity fixture commits",h.run(p));}
 expect("retained workspace count is bounded and LRU is evicted",h.analyzer.retainedWorkspaces.size()<=3&&!h.analyzer.retainedWorkspaces.contains(SemanticInputCapture::pathKey(b.workspaceRoot)));
 ProjectSnapshot empty=b;empty.systemVerilogFiles.clear();empty.allFiles.clear();h.analyzer.clearSemanticIndex();
 expect("empty authoritative workspace clears symbols relationships diagnostics",h.run(empty)&&SemanticIndex::getInstance()->snapshot()->symbolRecordCount()==0&&SemanticIndex::getInstance()->snapshot()->relationshipCount()==0&&SemanticIndex::getInstance()->snapshot()->rawDiagnosticCount()==0);
}
void retainedRemovalGuards(const QString& root){
 auto a=single(root+"/a","retained_a"),b=single(root+"/b","retained_b");
 const QString outside=root+"/outside.sv",content="module outside_revisited; endmodule\n";
 expect("retained removal fixture written",write(outside,content));
 Harness h;
 auto publishOutside=[&]{
  h.committed=false;h.analyzer.analyzeStandaloneFileContentAsync(outside,content,1);
  return waitFor([&]{return h.committed&&!h.analyzer.hasWorkspaceAnalysisInFlight();})&&symbol("outside_revisited");
 };
 expect("standalone publication precedes retained workspace",publishOutside());
 expect("workspace A removes standalone symbols",h.run(a)&&!symbol("outside_revisited"));
 const auto retained=h.analyzer.retainedWorkspaces.value(SemanticInputCapture::pathKey(a.workspaceRoot));
 auto* facts=EffectiveValueService::getInstance();
 expect("retained facts initially installable",retained&&facts->canInstallPreparedDocumentFacts(retained->facts));
 h.analyzer.clearSemanticIndex();expect("workspace B commits after A",h.run(b));
 h.analyzer.clearSemanticIndex();expect("standalone publication advances outside scope",publishOutside());
 expect("workspace-only revision check does not cover retained removals",retained&&facts->isComputationCurrent(a.systemVerilogFiles,retained->analysisRevision));
 expect("retained removal rejects newer outside publication",retained&&!facts->canInstallPreparedDocumentFacts(retained->facts));
 bool committed=false;
 expect("stale retained facts cannot run publication callback",retained&&!facts->installPreparedDocumentFacts(retained->facts,true,[&]{committed=true;return true;}).accepted&&!committed);
 expect("A revisit rebuilds stale retained removals and commits",h.run(a)&&h.slang&&symbol("retained_a")&&!symbol("outside_revisited"));
}
void includesAndAdapters(const QString& root){
 ProjectSnapshot p;p.workspaceRoot=root;p.includeDirs={root+"/first",root+"/second"};p.systemVerilogFiles={root+"/a.sv",root+"/b.sv"};p.allFiles=p.systemVerilogFiles;
 QDir().mkpath(p.includeDirs.first());
 write(root+"/second/pick.svh","module picked_low; endmodule\n");
 write(root+"/a.sv","`define ACROSS_FILES 7\n`include \"pick.svh\"\npackage shared_p; parameter K=`ACROSS_FILES; endpackage\n");
 write(root+"/b.sv","module b; localparam FROM_PREVIOUS=`ACROSS_FILES; logic [shared_p::K-1:0] data; endmodule\n");
 Harness h;h.analyzer.setMaxPublishedDiagnostics(2);h.analyzer.analyzeProject(p);
 expect("sync project adapter commits common symbols and ordered CU",h.committed&&symbol("FROM_PREVIOUS")&&symbol("picked_low")&&SemanticIndex::getInstance()->snapshot()->rawDiagnosticCount()==0);
 expect("async project uses identical captured scope",h.run(p)&&!h.slang&&symbol("FROM_PREVIOUS"));
 expect("higher precedence include created",write(root+"/first/pick.svh","module picked_high; endmodule\n"));
 expect("negative include lookup creation invalidates retained state",h.run(p)&&h.slang&&symbol("picked_high")&&!symbol("picked_low"));
 expect("higher precedence include deleted",QFile::remove(root+"/first/pick.svh"));
 expect("include deletion restores lower precedence source",h.run(p)&&h.slang&&symbol("picked_low")&&!symbol("picked_high"));
 const auto overlay=read(root+"/b.sv")+"module overlay_member; endmodule\n";
 h.committed=false;h.analyzer.analyzeOpenDocuments({{root+"/b.sv",overlay,21}});
 expect("sync open-document adapter preserves ordered workspace configuration",h.committed&&symbol("overlay_member")&&symbol("picked_low")&&SemanticIndex::getInstance()->snapshot()->rawDiagnosticCount()==0);
 h.committed=false;h.analyzer.analyzeFileContentAsync(root+"/b.sv",overlay+"module async_member; endmodule\n",22);
 expect("async overlay publishes through common terminal signal",waitFor([&]{return h.committed&&!h.analyzer.hasWorkspaceAnalysisInFlight();})&&symbol("async_member")&&symbol("picked_low"));
 const auto temp=root+"/outside/temp.sv";h.committed=false;
 h.analyzer.analyzeStandaloneFileContentAsync(temp,"module temporary_member; endmodule\n",7);
 expect("standalone adapter preserves out-of-scope publication",waitFor([&]{return h.committed&&!h.analyzer.hasWorkspaceAnalysisInFlight();})&&symbol("temporary_member")&&symbol("async_member"));
 expect("standalone text cannot contaminate workspace reuse",h.run(p)&&!symbol("temporary_member")&&!symbol("async_member")&&symbol("FROM_PREVIOUS"));
 h.analyzer.analyzeFileContent(root+"/b.sv",QStringLiteral(""),23);
 expect("empty synchronous file content is a real replacement",!symbol("b")&&symbol("picked_low"));
}
void rawDiagnostics(const QString& root){
 auto p=single(root,"diagnostics");QString text="module diagnostics; logic y;\n";for(int i=0;i<12;++i)text+=QString("assign y = undefined_%1;\n").arg(i);text+="endmodule\n";write(p.systemVerilogFiles.first(),text);
 Harness h;expect("diagnostic baseline commits",h.run(p));const auto before=SemanticIndex::getInstance()->snapshot();const auto count=before->rawDiagnosticCount();
 expect("display cap retains complete raw diagnostic ownership",count>2&&before->diagnostics().size()==2&&before->suppressedDiagnosticCount()==count-2);
 const auto cache=SemanticWorkspaceCache::directory(root)+"/current.zscache";
 expect("raw diagnostic snapshot is persisted",waitFor([&]{return QFileInfo(cache).size()>12;}));
 SemanticAnalysisRequest restore;restore.project=p;restore.generation=500;restore.runtimePolicy.maxDiagnostics=2;
 const auto restored=SemanticWorkspaceCache::restore(restore,{});
 expect("persistent restore retains suppressed raw diagnostic ownership",restored&&restored->preparedSnapshot->rawDiagnosticCount()==count);
 const auto file=p.systemVerilogFiles.first();const auto edited=QString("// prefix\n\n")+text;
 expect("trivia save remaps capped and uncapped diagnostics without Slang",h.run(p,{{file,edited}},SemanticAnalysisReason::Save,file)&&!h.slang);
 const auto after=SemanticIndex::getInstance()->snapshot();bool mapped=after->rawDiagnosticCount()==count&&before->rawDiagnosticCount()==count;
 if(mapped)for(int i=0;i<count;++i)mapped &= after->rawDiagnostics().at(i).line==before->rawDiagnostics().at(i).line+2;
 expect("suppressed diagnostic source ranges advance with the same publication",mapped);
 p.systemVerilogFiles.clear();p.allFiles.clear();expect("deleted file cannot be revived by old raw diagnostics",h.run(p)&&SemanticIndex::getInstance()->snapshot()->rawDiagnosticCount()==0);
}
void scopedSlangOutputs(const QString& root) {
    auto project = single(root, "parent");
    const auto parent = project.systemVerilogFiles.first(), child = root + "/leaf.sv", other = root + "/other.sv";
    const QString parentText = "module parent #(parameter int BASE=2)(input logic [7:0] a, output logic [7:0] y);\n"
        "leaf #(.W(BASE+1)) lo(a[2:0], y[2:0]); leaf #(.W(BASE+3)) hi(a[7:3], y[7:3]); endmodule\n";
    write(parent,parentText);
    write(child,"module leaf #(parameter int W=1)(input logic [W-1:0] i, output logic [W-1:0] o); assign o=i; endmodule\n");
    write(other,"module other(input logic i, output logic o); assign o=i; endmodule\n");
    project.systemVerilogFiles = {child,parent,other};
    project.allFiles = project.systemVerilogFiles;
    SlangManager manager;
    const auto collect = [&](const QStringList& selection, const QString& text) {
        SemanticAnalysisRequest request;
        request.project = project;
        request.sourceOverrides.insert(parent,text);
        SemanticInputCapture input(request);
        return manager.analyzeCapturedWorkspace(input,project.systemVerilogFiles,{root},{},{},{},{},nullptr,{},
                                                 nullptr,selection);
    };
    const auto full = collect({},parentText);
    const auto scoped = collect({parent},parentText);
    const auto parentKey = SemanticInputCapture::pathKey(parent), otherKey = SemanticInputCapture::pathKey(other);
    const auto overrides = [&](const auto& data) {
        QStringList values;
        for (const auto& fact : data.effectiveFacts)
            if (SemanticInputCapture::pathKey(fact.fileName)==parentKey && fact.kind==EffectiveValueFactKind::ParameterOverride)
                values.append(fact.stableSourceIdentity + "=" + fact.valueText);
        values.sort();
        return values;
    };
    const auto referenceOverrides = overrides(full);
    const auto selectedOverrides = overrides(scoped);
    if (referenceOverrides.size()!=2 || referenceOverrides!=selectedOverrides)
        qInfo() << "Caller-owned overrides, full and scoped" << referenceOverrides << selectedOverrides;
    expect("file-scoped collection retains both caller-owned parameter overrides",
           referenceOverrides.size()==2 && referenceOverrides==selectedOverrides);
    auto literals = parentText;
    literals.replace("BASE+1","3").replace("BASE+3","5");
    expect("literal override anchors match unrestricted compiler output",
           overrides(collect({},literals))==overrides(collect({parent},literals)));
    const auto wiring = [&](const auto& data) {
        QStringList rows;
        const auto facts = data.relationships.value(parentKey);
        for (const auto& row : facts.signalDependencies) {
            const auto& d = row.dependency;
            if (d.kind==SignalDependencyKind::Port) rows.append(d.fromObject+" "+d.fromBits.key()+" "+d.toObject+" "+d.toBits.key());
        }
        return rows;
    };
    expect("scoped extraction retains concrete caller wiring and omits independent assignments",
           full.error.isEmpty() && scoped.error.isEmpty() && wiring(full).size()==4 && wiring(full)==wiring(scoped)
           && !full.relationships.value(otherKey).assignments.isEmpty() && scoped.relationships.value(otherKey).assignments.isEmpty());
    write(root+"/width.svh","`define SCOPE_WIDTH 3\n");
    auto included = parentText;
    included.replace(".W(BASE+1)",".W(`SCOPE_WIDTH)");
    const auto fallback = collect({parent},QStringLiteral("`include \"width.svh\"\n")+included);
    expect("included macro source retains full collection and both instance bindings",
           fallback.error.isEmpty() && !fallback.relationships.value(otherKey).assignments.isEmpty()
           && wiring(fallback)==wiring(full));
}
void sharedTriviaEvidence(const QString& root) {
    auto project = single(root, "child");
    const auto file = project.systemVerilogFiles.first();
    const auto parent = root + "/parent.sv";
    const QString source = QStringLiteral("module child(input logic [3:0] a, output logic [3:0] y);\n"
        "logic [3:0] t;\nalways_comb begin t = a; y = t; end\nendmodule\n");
    write(file, source);
    write(parent, "module parent(input logic [7:0] a, output logic [7:0] y);\n"
                  "child u0(a[3:0], y[3:0]); child u1(a[7:4], y[7:4]); endmodule\n");
    project.systemVerilogFiles.append(parent);
    project.allFiles = project.systemVerilogFiles;
    Harness harness;
    expect("two differently wired instances publish", harness.run(project));
    const auto before = SemanticIndex::getInstance()->snapshot();
    const auto at = source.indexOf("always_comb");
    auto edited = source;
    edited.insert(at, QStringLiteral("// moved\n/* 中文 */ "));
    expect("shared trivia save reuses the elaborated design",
           harness.run(project, {{file,edited}}, SemanticAnalysisReason::Save,file) && !harness.slang);
    auto after = SemanticIndex::getInstance()->snapshot();
    SemanticAnalysisRequest request;
    request.generation = 100;
    request.project = project;
    request.changedFiles = project.systemVerilogFiles;
    request.impactHint = SemanticChangeImpact::WorkspaceConfig;
    request.reason = SemanticAnalysisReason::WorkspaceOpen;
    request.sourceOverrides.insert(file,edited);
    const auto fresh = IncrementalSemanticAnalysisWorker::analyze(request, {}, {}, {});
    expect("independent whole-design rebuild completes", bool(fresh.preparedSnapshot));
    if (!fresh.preparedSnapshot) return;
    const auto key = [](const SemanticSourceRange& r) {
        return std::tie(r.fileName,r.line,r.column,r.endLine,r.endColumn,r.position,r.length);
    };
    bool equal = true, trails = false, retained = false;
    QSet<QString> instances;
    for (const auto& owner : after->relationshipOwnerFiles()) {
        const auto actual = after->relationshipsOwnedByFile(owner);
        const auto expected = fresh.preparedSnapshot->relationshipsOwnedByFile(owner);
        const auto original = before->relationshipsOwnedByFile(owner);
        equal &= actual.size() == expected.size() && actual.size() == original.size();
        for (int i = 0; equal && i < actual.size(); ++i) {
            const auto& a = actual.at(i);
            const auto& b = expected.at(i);
            equal = a.fromStableKey == b.fromStableKey && a.toStableKey == b.toStableKey
                && a.fromAccessPath == b.fromAccessPath && a.toAccessPath == b.toAccessPath
                && a.evidenceText == b.evidenceText && key(a.evidenceRange) == key(b.evidenceRange)
                && bool(a.signalDependency) == bool(b.signalDependency);
            if (!equal || !a.signalDependency) continue;
            const auto& x = *a.signalDependency;
            const auto& y = *b.signalDependency;
            equal = x.processId == y.processId && key(x.boundaryEvidence) == key(y.boundaryEvidence)
                && x.fromObject == y.fromObject && x.toObject == y.toObject
                && x.fromBits.key() == y.fromBits.key() && x.toBits.key() == y.toBits.key()
                && std::equal(x.sourceTrail.cbegin(),x.sourceTrail.cend(),y.sourceTrail.cbegin(),y.sourceTrail.cend(),
                    [&](const auto& l,const auto& r){return key(l)==key(r);});
            if (!x.sourceTrail.isEmpty()) trails = true;
            if (x.boundaryEvidence.line == 4 && original.at(i).signalDependency->boundaryEvidence.line == 3) {
                instances.insert(x.fromInstance);
                retained = true;
            }
        }
    }
    expect("process, range, boundary, trail and bit slices agree with a complete rebuild", equal && trails);
    expect("both concrete processes move and the original snapshot retains its old anchors",
           retained && instances.contains("parent.u0") && instances.contains("parent.u1"));
}
void roleEvidenceTrivia(const QString& root) {
 auto p=single(root,"role_top");const auto file=p.systemVerilogFiles.first();
 const QString source="module role_child(input logic clk, d, output logic q);\n"
   "always_ff @(posedge clk) q <= d;\nendmodule\n"
   "module role_top; logic clk, d, q; role_child u_child(.*); endmodule\n";
 write(file,source);Harness h;
 expect("clock role fixture publishes",h.run(p)&&h.slang);
 const auto before=SemanticIndex::getInstance()->snapshotToken();
 expect("clock role proof prevents unsafe positional-only remapping",
        !SemanticSourceRemapper::canRemapSnapshot(*before.snapshot,file));
 SemanticAnalysisRequest idle;idle.generation=++h.generation;idle.project=p;
 idle.reason=SemanticAnalysisReason::EditIdle;idle.triviaOnlyGate=true;
 idle.triggerFile=file;idle.changedFiles={file};idle.sourceOverrides={{file,"\n"+source}};
 const auto state=h.analyzer.activeWorkspaceState;
 const auto rejected=IncrementalSemanticAnalysisWorker::analyze(idle,before.snapshot,state->dependencyGraph,
     [] {return false;},state->input,state);
 expect("idle trivia gate refuses role proof refresh without invoking Slang or publishing",
        rejected.disposition==SemanticAnalysisRequestDisposition::TriviaGateRejected
        &&!rejected.slangInvoked&&!rejected.preparedSnapshot
        &&SemanticIndex::getInstance()->snapshotToken().revision==before.revision);
 for(const auto& text : {QString("\n")+source, source, QString("\n")+source}) {
  expect("save and undo/redo refresh role evidence through normal semantic analysis",
         h.run(p,{{file,text}},SemanticAnalysisReason::Save,file)&&h.slang
         &&SemanticIndex::getInstance()->getCachedFileContent(file)==text);
 }
}
void configurationActivation(const QString& root){
 const auto a=single(root+"/a","a"),b=single(root+"/b","b");WorkspaceConfigurationService service;
 auto configuration=service.defaultConfiguration(a.workspaceRoot);configuration.defines={{"BEFORE","1"}};expect("initial project configuration saved",service.save(configuration));
 WorkspaceManager manager;manager.setRecentWorkspacePersistenceEnabledForTesting(false);
 expect("actual workspace A discovers files",manager.openWorkspace(a.workspaceRoot)&&waitFor([&]{return !manager.isWorkspaceScanActive();}));
 expect("actual workspace B discovers files",manager.openWorkspace(b.workspaceRoot)&&waitFor([&]{return !manager.isWorkspaceScanActive();}));
 configuration=service.load(a.workspaceRoot);configuration.defines={{"AFTER","2"}};configuration.topModule="a";expect("external project configuration saved",service.save(configuration));
 expect("reactivation reloads external configuration atomically",manager.switchWorkspace(0)&&waitFor([&]{return !manager.isWorkspaceScanActive();})&&manager.projectSnapshot().defines==configuration.defines&&manager.projectSnapshot().topModule=="a");
 manager.switchWorkspace(1);waitFor([&]{return !manager.isWorkspaceScanActive();});expect("external configuration removed",service.clear(a.workspaceRoot));
 expect("removing configuration does not revive cached settings",manager.switchWorkspace(0)&&waitFor([&]{return !manager.isWorkspaceScanActive();})&&manager.projectSnapshot().defines.isEmpty()&&manager.projectSnapshot().topModule.isEmpty());
}
void cancellation(const QString& root){
 const QString file=root+"/cancel.sv";QString source="module cancel;\n";for(int i=0;i<50000;++i)source+=QString("logic signal_%1;\n").arg(i);source+="endmodule\n";
 TSDocument doc;int checksInTree=0;QElapsedTimer timer;timer.start();
 expect("Tree-sitter full dependency parse obeys cancellation callback",!doc.setText(source,[&]{return ++checksInTree>=8;})&&checksInTree>=8&&timer.elapsed()<2000);
 SemanticAnalysisRequest r;r.sourceOverrides={{file,source}};SemanticInputCapture capture(r);SlangManager slang;int checksInSlang=0;timer.restart();
 auto parsed=slang.analyzeCapturedWorkspace(capture,{file},{root},{},{},[&]{return ++checksInSlang>=20;});
 expect("Slang parser unwinds cooperatively inside a source",parsed.cancelled&&checksInSlang>=20&&timer.elapsed()<2000);
 r.sourceOverrides={{file,"module cancel; function automatic int f(); int x=0; for(int i=0;i<1000000;i++) x+=i; return x; endfunction localparam P=f(); endmodule\n"}};SemanticInputCapture evalCapture(r);int checksInEval=0;timer.restart();
 auto evaluated=slang.analyzeCapturedWorkspace(evalCapture,{file},{root},{},{},[&]{return ++checksInEval>=30;});
 expect("Slang constant evaluation unwinds cooperatively",evaluated.cancelled&&checksInEval>=30&&timer.elapsed()<2000);
 Harness h;ProjectSnapshot p;p.workspaceRoot=root;p.systemVerilogFiles={file};p.allFiles={file};
 std::atomic<int> starts{0};h.analyzer.setWorkspaceWorkerStartGateForTesting([&](const auto&){++starts;});
 SemanticAnalysisRequest old;old.generation=9000;old.reason=SemanticAnalysisReason::WorkspaceOpen;old.project=p;old.sourceOverrides={{file,source}};old.changedFiles={file};
 h.analyzer.startSemanticAnalysisAsync(old);expect("obsolete worker actually starts",waitFor([&]{return starts.load()>0;}));QTest::qWait(30);
 timer.restart();for(int i=1;i<=8;++i){auto next=old;next.generation+=i;next.sourceOverrides={{file,QString("module latest_%1; endmodule\n").arg(i)}};h.analyzer.startSemanticAnalysisAsync(next);}
 expect("bounded latest-request slot converges without obsolete publication",waitFor([&]{return h.terminal==9008&&h.committed&&!h.analyzer.hasWorkspaceAnalysisInFlight();},5000)&&symbol("latest_8")&&!symbol("latest_1")&&starts.load()<=3);
 std::printf("latest_request_ready_ms=%lld worker_starts=%d\n",timer.elapsed(),starts.load());timer.restart();h.analyzer.shutdown();expect("cancelled work and retained results drain on shutdown",timer.elapsed()<2000&&h.analyzer.pendingPublicationRetirementsForTesting()==0);
}

bool blockingTerminalLifecycle(const QString& root, const QString& mode)
{
    SymbolAnalyzer analyzer;
    const bool pending = mode == "pending-shutdown";
    const bool workerBoundary = mode == "cancel" || mode == "shutdown"
        || mode == "supersede" || pending;
    std::atomic<int> started{0};
    std::atomic<bool> release{false};
    if (workerBoundary) {
        analyzer.setWorkspaceWorkerStartGateForTesting([&](const auto& cancelled) {
            if (++started != 1)
                return;
            while (!release.load() && !cancelled())
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        });
    }
    QHash<quint64, int> dropped, committed, failed;
    QObject::connect(&analyzer, &SymbolAnalyzer::semanticAnalysisDropped,
        [&](const auto& request, auto) { ++dropped[request.generation]; });
    QObject::connect(&analyzer, &SymbolAnalyzer::semanticAnalysisCommitted,
        [&](const auto& request, const auto&) { ++committed[request.generation]; });
    QObject::connect(&analyzer, &SymbolAnalyzer::semanticAnalysisFailed,
        [&](const auto& request, const auto&) { ++failed[request.generation]; });

    bool actionReturned = false, watchdogFired = false;
    auto stop = [&] {
        release.store(true);
        if (mode == "cancel") analyzer.cancelAllAnalysesAndWait();
        else analyzer.shutdown();
        actionReturned = true;
    };
    QTimer action;
    if (pending) {
        analyzer.analyzeFileContentAsync(root + "/first.sv", "module first; endmodule\n", 1);
        analyzer.startSemanticAnalysisAsync(analyzer.documentRequest(
            {{root + "/queued.sv", "module queued; endmodule\n", 1}}, false));
        QObject::connect(&analyzer, &SymbolAnalyzer::semanticAnalysisDropped,
            [&](const auto& request, auto) {
                if (request.generation == 2) {
                    expect("pending shutdown owns the queued synchronous request",
                           analyzer.pendingCompatibilityRequest.has_value());
                    stop();
                }
            });
    } else if (workerBoundary) {
        QObject::connect(&action, &QTimer::timeout, [&] {
            if (!started.load()) return;
            action.stop();
            if (mode == "supersede") {
                analyzer.startSemanticAnalysisAsync(analyzer.documentRequest(
                    {{root + "/sync.sv", "module latest_terminal; endmodule\n", 2}}, false));
                actionReturned = true;
            } else {
                stop();
            }
        });
        action.start(1);
    } else if (mode == "publication-shutdown") {
        QObject::connect(&analyzer, &SymbolAnalyzer::semanticAnalysisTelemetry,
            [&](const auto& telemetry) {
                if (telemetry.stage == SemanticAnalysisStage::Worker) {
                    expect("publication shutdown occurs after worker handoff",
                           !analyzer.workspaceAnalysisWatcher && analyzer.pendingWorkspacePublication);
                    stop();
                }
            });
    } else if (mode == "observer-shutdown") {
        QObject::connect(&analyzer, &SymbolAnalyzer::semanticAnalysisTelemetry,
            [&](const auto& telemetry) {
                if (telemetry.stage == SemanticAnalysisStage::Publication)
                    stop();
            });
    } else {
        QObject::connect(&analyzer, &SymbolAnalyzer::semanticAnalysisCommitted,
                         &analyzer, [&](const auto&, const auto&) { stop(); });
    }
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog, &QTimer::timeout, [&] {
        watchdogFired = true;
        release.store(true);
        analyzer.cancelAllAnalysesAndWait();
        QCoreApplication::exit(99); // Test escape only; never a product timeout.
    });
    watchdog.start(3000);
    const auto before = SemanticIndex::getInstance()->snapshotToken();
    QElapsedTimer elapsed;
    elapsed.start();
    analyzer.analyzeFileContent(root + "/sync.sv", "module synchronous_terminal; endmodule\n", 1);
    watchdog.stop();
    action.stop();
    release.store(true);
    const auto generation = pending ? 3u : 1u;
    expect("blocking compatibility call returns through its terminal, without watchdog",
           actionReturned && !watchdogFired && elapsed.elapsed() < 3000);
    if (mode == "supersede") {
        expect("replacement request still commits after synchronous predecessor returns",
               waitFor([&] { return committed.value(2) == 1 && !analyzer.hasWorkspaceAnalysisInFlight(); })
                   && symbol("latest_terminal") && !symbol("synchronous_terminal"));
    } else if (workerBoundary || mode == "publication-shutdown") {
        expect("cancelled request never installs a snapshot",
               SemanticIndex::getInstance()->snapshotToken().revision == before.revision);
    }
    analyzer.shutdown();
    QTest::qWait(10); // A queued finished notification must not send a second terminal.
    expect("accepted synchronous request receives exactly one terminal",
           dropped.value(generation) + committed.value(generation) + failed.value(generation) == 1
               && failed.value(generation) == 0
               && committed.value(generation) == (mode == "committed-shutdown" ? 1 : 0));
    if (pending)
        expect("shutdown completes active and pending requests independently",
               dropped.value(1) == 1 && dropped.value(2) == 1);
    expect("terminal notification teardown drains owned results",
           analyzer.pendingPublicationRetirementsForTesting() == 0);
    std::printf("terminal_mode=%s worker_starts=%d dropped=%d committed=%d watchdog=%d elapsed_ms=%lld\n",
                qPrintable(mode), started.load(), dropped.value(generation), committed.value(generation),
                watchdogFired, elapsed.elapsed());
    return !watchdogFired;
}
#include "semantic_workspace_cache_checks.h"
}
int main(int argc,char**argv){
 std::setvbuf(stdout,nullptr,_IONBF,0);QApplication app(argc,argv);QTemporaryDir temp,profile;if(!temp.isValid()||!profile.isValid())return 2;
 QCoreApplication::setApplicationName("ZeroSlack-Semantic-Contract");QSettings::setDefaultFormat(QSettings::IniFormat);QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,profile.path());QSettings::setPath(QSettings::IniFormat,QSettings::SystemScope,profile.path());qputenv("ZEROSLACK_SESSION_STORAGE_PATH",(profile.path()+"/sessions.ini").toUtf8());
 if(app.arguments().size()==4 && app.arguments().at(1)=="--cache-child") return persistentChild(app.arguments().at(2),app.arguments().at(3));
 if(app.arguments().value(1)=="--path-case") {
     const QString root=app.arguments().value(2,temp.path());
     if(!QDir(root).exists() || !QDir(root).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
         return 2;
     caseSensitiveInputs(QFileInfo(root).absoluteFilePath()); return failures ? 1 : 0;
 }
 caseSensitiveInputs(temp.path()+"/path-case");
 concurrentSourceReplacement(temp.path()+"/concurrent");
 indexFileProgress(temp.path()+"/file-count");
 compiledFsmBranches(temp.path()+"/fsm");
 cachedGenerateInstances(temp.path()+"/generate");
 scopedSlangOutputs(temp.path()+"/scoped");
 tracePublication(temp.path()+"/trace-publication");SemanticIndex::getInstance()->clearSemanticState();EffectiveValueService::getInstance()->clearPublishedFacts();
 designPublication(temp.path()+"/design-publication");SemanticIndex::getInstance()->clearSemanticState();EffectiveValueService::getInstance()->clearPublishedFacts();
 persistentCache(temp.path()+"/persistent");SemanticIndex::getInstance()->clearSemanticState();EffectiveValueService::getInstance()->clearPublishedFacts();
 retainedInputs(temp.path()+"/retained");SemanticIndex::getInstance()->clearSemanticState();EffectiveValueService::getInstance()->clearPublishedFacts();
 retainedRemovalGuards(temp.path()+"/retained-removals");SemanticIndex::getInstance()->clearSemanticState();EffectiveValueService::getInstance()->clearPublishedFacts();
 includesAndAdapters(temp.path()+"/adapters");SemanticIndex::getInstance()->clearSemanticState();EffectiveValueService::getInstance()->clearPublishedFacts();
 rawDiagnostics(temp.path()+"/raw");SemanticIndex::getInstance()->clearSemanticState();EffectiveValueService::getInstance()->clearPublishedFacts();
 sharedTriviaEvidence(temp.path()+"/shared-trivia");SemanticIndex::getInstance()->clearSemanticState();EffectiveValueService::getInstance()->clearPublishedFacts();
 roleEvidenceTrivia(temp.path()+"/role-trivia");SemanticIndex::getInstance()->clearSemanticState();EffectiveValueService::getInstance()->clearPublishedFacts();
 configurationActivation(temp.path()+"/configuration");cancellation(temp.path()+"/cancellation");
 for (const auto& mode : {"cancel", "shutdown", "supersede", "pending-shutdown",
                          "publication-shutdown", "observer-shutdown", "committed-shutdown"}) {
     if (!blockingTerminalLifecycle(temp.path()+"/terminal", QString::fromLatin1(mode))) break;
 }
 std::printf("%d checks, %d failures\n",checks,failures);return failures?1:0;
}
