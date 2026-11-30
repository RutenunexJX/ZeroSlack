#include "smartrelationshipbuilder.h"
#include "slangsignalcapture.h"
#include "semanticindex.h"
#include "semanticindexsnapshot.h"
#include <QScopeGuard>
#include <exception>
#include <utility>

SmartRelationshipBuilder::SmartRelationshipBuilder(
    SymbolRelationshipEngine* engine,
    SlangManager* slangManager,
    SymbolRecordProvider symbolRecordProvider,
    QObject *parent)
    : QObject(parent),
      relationshipEngine(engine),
      m_slangManager(slangManager),
      m_symbolRecordProvider(std::move(symbolRecordProvider))
{
}
// Every semantic worker owns its builder; no borrowed QObject outlives it.
SmartRelationshipBuilder::~SmartRelationshipBuilder() = default;

void SmartRelationshipBuilder::bindSignalDeclarations(const AnalysisContext& context, SlangSignalBindings& bindings)
{
    bindings.handles.reserve(bindings.capture.declarations.size());
    for (const auto& declaration : bindings.capture.declarations) {
        if (checkCancellation(context.currentFileName)) break;
        bindings.handles.append(findValueHandle(declaration, {}, context, declaration.location.startLine));
    }
}

void SmartRelationshipBuilder::bindSignalDeclarations(const QString& fileName, const SemanticIndexSnapshot& snapshot,
                                                     SlangSignalBindings& bindings)
{
    if (snapshot.symbolRecordCount(fileName) == 0) return;
    AnalysisContext context;
    context.currentFileName = fileName;
    context.snapshot = &snapshot;
    bindSignalDeclarations(context, bindings);
}

QVector<RelationshipToAdd> SmartRelationshipBuilder::computeModuleInstantiations(
    const QString& file, const SemanticIndexSnapshot& snapshot, const QVector<ModuleInstantiationInfo>& instances)
{
    QVector<RelationshipToAdd> rows;
    const auto records = snapshot.getSymbolRecords(file);
    if (records.isEmpty() || checkCancellation(file)) return rows;
    AnalysisContext context;
    setupAnalysisContextFromRecords(file, records, &snapshot, context);
    context.relationshipInfo.moduleInstantiations = instances;
    context.relationshipInfoLoaded = true;
    collectResults = &rows;
    const auto clear = qScopeGuard([this] { collectResults = nullptr; });
    analyzeModuleInstantiations({}, context);
    return rows;
}

QVector<RelationshipToAdd> SmartRelationshipBuilder::computeRelationships(
    const QString& fileName,
    const QString& content,
    const QList<SemanticSymbolRecord>& fileSymbolRecords,
    const SemanticIndexSnapshot* snapshot)
{
    return computeRelationships(fileName,
                                content,
                                fileSymbolRecords,
                                snapshot,
                                QStringList(),
                                QHash<QString, QString>());
}

QVector<RelationshipToAdd> SmartRelationshipBuilder::computeRelationships(
    const QString& fileName,
    const QString& content,
    const QList<SemanticSymbolRecord>& fileSymbolRecords,
    const SemanticIndexSnapshot* snapshot,
    const QStringList& includeDirs,
    const QHash<QString, QString>& defines,
    const RelationshipExtractionInfo* precomputedRelationshipInfo)
{
    return computeRelationships(fileName, content, fileSymbolRecords, snapshot,
                                includeDirs, defines, precomputedRelationshipInfo, nullptr);
}

QVector<RelationshipToAdd> SmartRelationshipBuilder::computeRelationships(
    const QString& fileName, const QString& content, const QList<SemanticSymbolRecord>& fileSymbolRecords,
    const SemanticIndexSnapshot* snapshot, const QStringList& includeDirs,
    const QHash<QString, QString>& defines, const RelationshipExtractionInfo* precomputedRelationshipInfo,
    SlangSignalBindings* bindings)
{
    return computeRelationships(fileName, content, fileSymbolRecords, snapshot, includeDirs, defines,
                                precomputedRelationshipInfo, bindings, nullptr);
}

QVector<RelationshipToAdd> SmartRelationshipBuilder::computeRelationships(
    const QString& fileName, const QString& content, const QList<SemanticSymbolRecord>& fileSymbolRecords,
    const SemanticIndexSnapshot* snapshot, const QStringList& includeDirs,
    const QHash<QString, QString>& defines, const RelationshipExtractionInfo* precomputedRelationshipInfo,
    SlangSignalBindings* bindings, const QVector<RelationshipToAdd>* preparedInstantiations)
{
    QVector<RelationshipToAdd> result;
    if (checkCancellation(fileName))
        return result;
    if (fileSymbolRecords.isEmpty())
        return result;

    try {
        AnalysisContext context;
        setupAnalysisContextFromRecords(fileName,
                                        fileSymbolRecords,
                                        snapshot,
                                        context);
        context.includeDirs = includeDirs;
        context.defines = defines;
        if (precomputedRelationshipInfo) {
            context.relationshipInfo = *precomputedRelationshipInfo;
            context.relationshipInfoLoaded = true;
        }

        collectResults = &result;

        if (preparedInstantiations)
            result = *preparedInstantiations;
        else
            analyzeModuleInstantiations(content, context);
        if (checkCancellation(fileName)) { collectResults = nullptr; return result; }

        analyzeVariableAssignments(content, context);
        if (checkCancellation(fileName)) { collectResults = nullptr; return result; }

        if (bindings) {
            bindings->insertAt = result.size();
            bindSignalDeclarations(context, *bindings);
        } else {
            analyzeSignalDependencies(content, context);
        }
        if (checkCancellation(fileName)) { collectResults = nullptr; return result; }

        analyzeVariableReferences(content, context);
        if (checkCancellation(fileName)) { collectResults = nullptr; return result; }

        analyzeTaskFunctionCalls(content, context);
        if (checkCancellation(fileName)) { collectResults = nullptr; return result; }

        if (enableAdvancedAnalysis) {
            analyzeAlwaysBlocks(content, context);
            if (checkCancellation(fileName)) { collectResults = nullptr; return result; }

            analyzeClockResetRelationships(content, context);
            if (checkCancellation(fileName)) { collectResults = nullptr; return result; }
        }

        collectResults = nullptr;
    } catch (const std::exception& error) {
        collectResults = nullptr;
        emit analysisError(
            fileName,
            QStringLiteral("Relationship analysis failed: %1")
                .arg(QString::fromUtf8(error.what())));
    } catch (...) {
        collectResults = nullptr;
        emit analysisError(
            fileName,
            QStringLiteral("Relationship analysis failed with an unknown exception."));
    }
    return result;
}

QHash<QString, RelationshipExtractionInfo>
SmartRelationshipBuilder::extractWorkspaceRelationshipInfo(
    const QStringList& filePaths,
    const QStringList& includeDirs,
    const QHash<QString, QString>& defines) const
{
    if (!m_slangManager)
        return {};
    return m_slangManager->extractWorkspaceRelationshipInfo(filePaths,
                                                            includeDirs,
                                                            defines,
                                                            [this]() {
                                                                return isCancelled();
                                                            });
}

QHash<QString, RelationshipExtractionInfo>
SmartRelationshipBuilder::extractOverlayWorkspaceRelationshipInfo(
    const QHash<QString, QString>& fileContents,
    const QStringList& includeDirs,
    const QHash<QString, QString>& defines,
    const QStringList& orderedFilePaths) const
{
    if (!m_slangManager)
        return {};
    return m_slangManager->extractOverlayWorkspaceRelationshipInfo(
        fileContents,
        includeDirs,
        defines,
        [this]() {
            return isCancelled();
        },
        orderedFilePaths);
}

void SmartRelationshipBuilder::cancelAnalysis()
{
    cancelled.store(true);
    emit analysisCancelled();
}

void SmartRelationshipBuilder::resetCancellation()
{
    cancelled.store(false);
}

bool SmartRelationshipBuilder::checkCancellation(const QString& currentFile)
{
    if (cancelled.load()) {
        if (!currentFile.isEmpty()) {
            emit analysisError(currentFile, "Analysis cancelled by user");
        }
        return true;
    }
    return false;
}
