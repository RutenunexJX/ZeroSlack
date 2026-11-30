#include "slangmanager.h"
#include "slangcompilationcollectors.h"
#include "semanticanalysisinput.h"
#include "slangparseoptions.h"
#include "slangpreprocessorfacts.h"
#include "slangsymbolcollector.h"
#include "slangsymbolcollectorhelpers.h"
#include "slangsignalcapture.h"
#include "slangsignaldependencies.h"
#include "slangrelationshiphelpers.h"
#include "slangoutputscope.h"
#include "slangsymbolpresentation.h"

#include <slang/parsing/ParserMetadata.h>
#include <slang/syntax/AllSyntax.h>
#include <slang/syntax/SyntaxTree.h>
#include <slang/text/SourceManager.h>
#include <slang/ZeroSlackCancellation.h>
#include <QSet>
#include <QDir>
#include <QFileInfo>
#include <QScopeGuard>
#include <stdexcept>
#include <vector>
#include <utility>

namespace {
bool traceDirectDeclaration(slang::ast::Compilation& compilation, const QList<SemanticSymbolRecord>& records,
    const SignalTraceSelection& selection, const SlangTracePriority& priority, const std::function<bool()>& cancelled)
{
    qsizetype target = -1;
    for (qsizetype i = 0; i < records.size(); ++i) {
        const auto& r = records.at(i);
        if (r.name != selection.name || SemanticInputCapture::pathKey(r.location.fileName) != selection.fileName) continue;
        const auto metadata = semanticMetadataForSymbolRecord(r);
        if (!SymbolTaxonomy::isSignalDeclaration(metadata) && !SymbolTaxonomy::isPortDeclaration(metadata)) continue;
        if (target >= 0) return false;
        target = i;
    }
    if (target < 0) return false;
    auto subject = records.at(target);
    if (!slang_symbols::populateDirectTraceTarget(compilation,subject,cancelled)) return false;
    SlangTracePriority early;
    early.takeRequested = [&] { return selection; };
    early.ready = [&](const SignalTraceSelection& selected, const SlangSignalCaptures& captured) {
        auto declarations = records;
        declarations[target] = std::move(subject);
        priority.declarationsReady(selected,captured,std::move(declarations));
    };
    slang_relationship::detail::CompilationValueBindings bindings(compilation.getSourceManager());
    return collectRequestedSlangSignal(compilation,bindings,cancelled,&early);
}
}

SlangWorkspaceAnalysis SlangManager::analyzeCapturedWorkspace(
    SemanticInputCapture& input, const QStringList& orderedFiles,
    const QStringList& includeDirs, const QHash<QString, QString>& defines,
    const QString& topModule, const std::function<bool()>& isCancelled,
    SlangAnalysisOutputs outputs, SlangSignalCaptures* captures)
{
    return analyzeCapturedWorkspace(input, orderedFiles, includeDirs, defines, topModule,
                                    isCancelled, outputs, captures, {});
}

SlangWorkspaceAnalysis SlangManager::analyzeCapturedWorkspace(
    SemanticInputCapture& input, const QStringList& orderedFiles,
    const QStringList& includeDirs, const QHash<QString, QString>& defines,
    const QString& topModule, const std::function<bool()>& isCancelled,
    SlangAnalysisOutputs outputs)
{
    return analyzeCapturedWorkspace(input, orderedFiles, includeDirs, defines, topModule,
                                    isCancelled, outputs, nullptr);
}

SlangWorkspaceAnalysis SlangManager::analyzeCapturedWorkspace(
    SemanticInputCapture& input, const QStringList& orderedFiles,
    const QStringList& includeDirs, const QHash<QString, QString>& defines,
    const QString& topModule, const std::function<bool()>& isCancelled,
    SlangAnalysisOutputs outputs, SlangSignalCaptures* captures, const SlangDesignReady& designReady)
{
    return analyzeCapturedWorkspace(input, orderedFiles, includeDirs, defines, topModule, isCancelled,
                                    outputs, captures, designReady, nullptr);
}

SlangWorkspaceAnalysis SlangManager::analyzeCapturedWorkspace(
    SemanticInputCapture& input, const QStringList& orderedFiles,
    const QStringList& includeDirs, const QHash<QString, QString>& defines,
    const QString& topModule, const std::function<bool()>& isCancelled,
    SlangAnalysisOutputs outputs, SlangSignalCaptures* captures, const SlangDesignReady& designReady,
    const SlangTracePriority* tracePriority)
{
    return analyzeCapturedWorkspace(input, orderedFiles, includeDirs, defines, topModule, isCancelled,
                                    outputs, captures, designReady, tracePriority, {});
}

SlangWorkspaceAnalysis SlangManager::analyzeCapturedWorkspace(
    SemanticInputCapture& input, const QStringList& orderedFiles,
    const QStringList& includeDirs, const QHash<QString, QString>& defines,
    const QString& topModule, const std::function<bool()>& isCancelled,
    SlangAnalysisOutputs outputs, SlangSignalCaptures* captures, const SlangDesignReady& designReady,
    const SlangTracePriority* tracePriority, const QStringList& outputFiles)
{
    SlangWorkspaceAnalysis result;
    SlangSignalCaptures pending;
    if (captures) captures->clear();
    auto cancelled = [&] { return isCancelled && isCancelled(); };
    if (cancelled()) {
        result.cancelled = true;
        return result;
    }
    try {
        const slang::zeroslack::CancellationScope cancellationScope(isCancelled);
        // The entire Slang object graph belongs to this stack frame. In-memory
        // sources and all (including macro-generated) include lookups pass
        // through the same capture; extractors cannot reread disk independently.
        input.beginCompilationObservation();
        slang::SourceManager sourceManager;
        slang_symbols::detail::resetQTextDocumentSourcePositionCache(&sourceManager);
        const auto releasePositions = qScopeGuard([] {
            slang_symbols::detail::resetQTextDocumentSourcePositionCache(nullptr);
        });
        sourceManager.setDisableProximatePaths(true);
        sourceManager.setSourceLoader([&input](const std::filesystem::path& path,
                                               slang::SmallVector<char>& buffer) {
            const auto utf8 = path.generic_u8string();
            const auto& source = input.source(QString::fromUtf8(
                reinterpret_cast<const char*>(utf8.data()), qsizetype(utf8.size())));
            if (!source.readable)
                return std::make_error_code(std::errc::no_such_file_or_directory);
            const QByteArray bytes = source.text.toUtf8();
            buffer.insert(buffer.end(), bytes.cbegin(), bytes.cend());
            buffer.push_back('\0');
            return std::error_code{};
        });
        std::vector<slang::SourceBuffer> buffers;
        QSet<QString> seen;
        SlangOutputScope scope;
        for (const auto& file : outputFiles) scope.outputFiles.insert(SemanticInputCapture::pathKey(file));
        for (const QString& file : orderedFiles) {
            if (cancelled()) {
                result.cancelled = true;
                return result;
            }
            const QString key = SemanticInputCapture::pathKey(file);
            if (seen.contains(key))
                continue;
            seen.insert(key);
            const auto& source = input.source(key);
            if (!source.readable)
                throw std::runtime_error(QStringLiteral("Unable to read semantic source: %1").arg(file).toStdString());
            // Capture keys are case folded on Windows, but source locations
            // retain the spelling supplied by the workspace / editor.
            const std::string path = QDir::cleanPath(QDir::fromNativeSeparators(
                QFileInfo(file).absoluteFilePath())).toUtf8().toStdString();
            const QByteArray bytes = source.text.toUtf8();
            auto buffer = sourceManager.assignText(path,
                std::string_view(bytes.constData(), size_t(bytes.size())));
            sourceManager.addLineDirective(slang::SourceLocation(buffer.id, 0), 2, path, 0);
            buffers.push_back(buffer);
            if (!scope.outputFiles.isEmpty() && !scope.outputFiles.contains(key))
                scope.excludedBuffers.insert(buffer.id.getId());
        }
        if (buffers.empty())
            return result;
        const auto tree = slang::syntax::SyntaxTree::fromBuffers(buffers, sourceManager,
            slang_parse_options::makeSyntaxOptions(
                slang_parse_options::effectiveIncludeDirsForFiles(orderedFiles, includeDirs), defines));
        if (!tree)
            throw std::runtime_error("Slang did not produce a syntax tree");
        auto bufferPath = [&](slang::BufferID id) {
            const auto path = sourceManager.getFullPath(id).generic_u8string();
            return SemanticInputCapture::pathKey(QString::fromUtf8(
                reinterpret_cast<const char*>(path.data()), qsizetype(path.size())));
        };
        for (auto id : sourceManager.getAllBuffers()) {
            if (!sourceManager.isFileLoc(slang::SourceLocation(id, 0))) {
                scope.excludedBuffers.clear();
                continue;
            }
            const QString file = bufferPath(id);
            if (file.isEmpty() || !input.input().sources.contains(file)
                || !input.input().sources.value(file).readable)
                continue;
            result.includesByFile[file];
            if (outputs.relationships)
                result.relationships[file];
            const auto from = sourceManager.getIncludedFrom(id);
            if (from.valid()) {
                scope.excludedBuffers.clear();
                const QString parent = bufferPath(sourceManager.getFullyExpandedLoc(from).buffer());
                if (input.input().sources.contains(parent)
                    && !result.includesByFile[parent].contains(file))
                    result.includesByFile[parent].append(file);
            }
        }
        auto options = slang_parse_options::makeCompilationOptions();
        const std::string top = topModule.toUtf8().toStdString();
        if (!top.empty())
            options.insertOrGet<slang::ast::CompilationOptions>().topModules.emplace(top);
        slang::ast::Compilation compilation(options);
        compilation.addSyntaxTree(tree);
        if (tree->getMetadata().hasBindDirectives || tree->getMetadata().hasDefparams
            || !seen.contains(scope.outputFiles))
            scope.excludedBuffers.clear();
        if (!scope.excludedBuffers.isEmpty()) {
            const auto* unit = tree->root().as_if<slang::syntax::CompilationUnitSyntax>();
            if (!unit || std::any_of(unit->members.begin(), unit->members.end(), [](const auto* member) {
                const auto range = member->sourceRange();
                return !range.start() || !range.end() || range.start().buffer() != range.end().buffer();
            })) scope.excludedBuffers.clear();
        }
        const auto* selected = scope.excludedBuffers.isEmpty() ? nullptr : &scope;
        SlangTracePriority priority = tracePriority ? *tracePriority : SlangTracePriority{};
        SignalTraceSelection deferred;
        std::function<void(const QList<SemanticSymbolRecord>&)> onDeclarations;
        if (priority.declarationsReady && priority.takeRequested) {
            const auto takeRequested = priority.takeRequested;
            priority.takeRequested = [&,takeRequested] {
                return deferred.isValid() ? std::exchange(deferred,{}) : takeRequested();
            };
            onDeclarations = [&](const QList<SemanticSymbolRecord>& records) {
                const auto selected = priority.takeRequested();
                if (selected.isValid() && !traceDirectDeclaration(compilation,records,selected,priority,cancelled))
                    deferred = selected;
            };
        }
        if (outputs.symbols && !cancelled()) {
            slang_symbols::collectSymbolRecords(compilation, result.symbols, isCancelled, &result.effectiveFacts, onDeclarations, selected);
            result.symbols.append(slang_preprocessor_facts::collect(*tree));
            for (auto& record : result.symbols)
                record.compilationUnitFileName = orderedFiles.first();
        }
        if (outputs.diagnostics && !cancelled())
            result.diagnostics = slang_collectors::diagnostics(compilation, *tree, isCancelled);
        if (outputs.relationships && !cancelled()) {
            if (tracePriority && tracePriority->prepareSymbols) tracePriority->prepareSymbols(result);
            auto extracted = slang_collectors::relationships(compilation, isCancelled, captures ? &pending : nullptr,
                [&](const QVector<ModuleInstantiationInfo>& instances) {
                    if (designReady) designReady(result, instances);
                }, tracePriority ? &priority : nullptr, selected);
            for (auto it = extracted.begin(); it != extracted.end(); ++it) {
                if (!outputs.shareSignalRows) {
                    auto batches = std::move(it->signalBatches);
                    for (const auto& batch : batches) {
                        if (cancelled()) break;
                        for (auto row : batch.rows) {
                            row.dependency = batch.concrete(row.dependency);
                            it->signalDependencies.append(std::move(row));
                        }
                    }
                }
                const auto file = SemanticInputCapture::pathKey(it.key());
                if (!result.relationships.contains(file)) {
                    result.relationships.insert(file, std::move(it.value()));
                    continue;
                }
                auto& target = result.relationships[file];
                target.moduleInstantiations += it->moduleInstantiations;
                target.subroutineCalls += it->subroutineCalls;
                target.assignments += it->assignments;
                target.conditionReferences += it->conditionReferences;
                target.timingSignals += it->timingSignals;
                target.signalDependencies += it->signalDependencies;
                target.signalBatches += it->signalBatches;
            }
        }
    } catch (const std::exception& error) {
        result = {};
        result.error = QString::fromUtf8(error.what());
    } catch (...) {
        result = {};
        result.error = QStringLiteral("Slang analysis failed");
    }
    if (cancelled()) {
        result = {};
        result.cancelled = true;
    }
    if (captures && !result.cancelled && result.error.isEmpty()) *captures = std::move(pending);
    return result;
}

SlangWorkspaceAnalysis SlangManager::analyzeOverlayWorkspace(
    const QHash<QString, QString>& contents, const QStringList& orderedFiles,
    const QStringList& includeDirs, const QHash<QString, QString>& defines,
    const std::function<bool()>& cancelled, SlangAnalysisOutputs outputs)
{
    SemanticAnalysisRequest request;
    request.sourceOverrides = contents;
    SemanticInputCapture input(request);
    QStringList files;
    QSet<QString> seen;
    for (const QString& file : orderedFiles) {
        const QString key = SemanticInputCapture::pathKey(file);
        if (!seen.contains(key)) {
            seen.insert(key);
            files.append(file);
        }
    }
    QStringList extras;
    for (auto it = contents.cbegin(); it != contents.cend(); ++it)
        if (!seen.contains(SemanticInputCapture::pathKey(it.key())))
            extras.append(it.key());
    extras.sort(Qt::CaseSensitive);
    files.append(extras);
    return analyzeCapturedWorkspace(input, files, includeDirs, defines, {}, cancelled, outputs);
}
