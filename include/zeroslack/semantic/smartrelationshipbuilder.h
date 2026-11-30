#ifndef SMARTRELATIONSHIPBUILDER_H
#define SMARTRELATIONSHIPBUILDER_H

#include <zeroslack/semantic/semanticapi.h>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QHash>
#include <QList>
#include <functional>
#include <zeroslack/semantic/slangmanager.h>
#include <zeroslack/semantic/symbolrelationshipengine.h>
#include <QVector>
#include <atomic>
#include <memory>

class SemanticIndexSnapshot;
struct SemanticSymbolRecord;
struct SlangSignalBindings;

struct RelationshipToAdd {
    int fromId;
    int toId;
    SymbolRelationshipEngine::RelationType type;
    QString context;
    int confidence;
    SemanticSourceRange evidenceRange;
    QString fromAccessPath;
    QString toAccessPath;
    bool exactValueForward = false;
    std::shared_ptr<const SemanticSignalDependency> signalDependency;
};

class ZEROSLACK_SEMANTIC_API SmartRelationshipBuilder : public QObject
{
    Q_OBJECT

public:
    using SymbolRecordProvider =
        std::function<QList<SemanticSymbolRecord>(const QString& fileName)>;

    explicit SmartRelationshipBuilder(SymbolRelationshipEngine* engine,
                                    SlangManager* slangManager,
                                    SymbolRecordProvider symbolRecordProvider = {},
                                    QObject *parent = nullptr);
    ~SmartRelationshipBuilder();

    QVector<RelationshipToAdd> computeRelationships(
        const QString& fileName,
        const QString& content,
        const QList<SemanticSymbolRecord>& fileSymbolRecords,
        const SemanticIndexSnapshot* snapshot);
    QVector<RelationshipToAdd> computeRelationships(
        const QString& fileName,
        const QString& content,
        const QList<SemanticSymbolRecord>& fileSymbolRecords,
        const SemanticIndexSnapshot* snapshot,
        const QStringList& includeDirs,
        const QHash<QString, QString>& defines,
        const RelationshipExtractionInfo* precomputedRelationshipInfo = nullptr);
    QVector<RelationshipToAdd> computeRelationships(
        const QString& fileName, const QString& content,
        const QList<SemanticSymbolRecord>& fileSymbolRecords, const SemanticIndexSnapshot* snapshot,
        const QStringList& includeDirs, const QHash<QString, QString>& defines,
        const RelationshipExtractionInfo* precomputedRelationshipInfo, SlangSignalBindings* bindings);
    QVector<RelationshipToAdd> computeRelationships(
        const QString& fileName, const QString& content,
        const QList<SemanticSymbolRecord>& fileSymbolRecords, const SemanticIndexSnapshot* snapshot,
        const QStringList& includeDirs, const QHash<QString, QString>& defines,
        const RelationshipExtractionInfo* precomputedRelationshipInfo, SlangSignalBindings* bindings,
        const QVector<RelationshipToAdd>* preparedInstantiations);
    QVector<RelationshipToAdd> computeModuleInstantiations(const QString& file,
        const SemanticIndexSnapshot& snapshot, const QVector<ModuleInstantiationInfo>& instances);
    QHash<QString, RelationshipExtractionInfo> extractWorkspaceRelationshipInfo(
        const QStringList& filePaths,
        const QStringList& includeDirs,
        const QHash<QString, QString>& defines) const;
    QHash<QString, RelationshipExtractionInfo>
    extractOverlayWorkspaceRelationshipInfo(
        const QHash<QString, QString>& fileContents,
        const QStringList& includeDirs,
        const QHash<QString, QString>& defines,
        const QStringList& orderedFilePaths) const;

    void cancelAnalysis();
    void bindSignalDeclarations(const QString& fileName, const SemanticIndexSnapshot& snapshot,
                                SlangSignalBindings& bindings);
    void resetCancellation();
    bool isCancelled() const { return cancelled; }

signals:
    void analysisError(const QString& fileName, const QString& error);
    void analysisCancelled();

private:
    SymbolRelationshipEngine* relationshipEngine;
    SlangManager* m_slangManager = nullptr;
    SymbolRecordProvider m_symbolRecordProvider;

    bool enableAdvancedAnalysis = true;
    int confidenceThreshold = 50;

    std::atomic<bool> cancelled{false};
    bool checkCancellation(const QString& currentFile = "");

    struct AnalysisContext {
        QString currentFileName;
        QString currentModuleName;
        int currentModuleLocalHandle = -1;
        QHash<QString, int> localSymbolHandles;
        QHash<QString, QList<SemanticSymbolRecord>> recordsByName;
        QHash<int, SemanticSymbolRecord> recordsByLocalHandle;
        mutable QHash<QString, SemanticSymbolRecord> symbolRecordLookupCache;
        mutable QHash<int, int> containingModuleHandleByLine;
        QList<SemanticSymbolRecord> moduleRecords;
        QList<SemanticSymbolRecord> fileSymbolRecords;
        RelationshipExtractionInfo relationshipInfo;
        bool relationshipInfoLoaded = false;
        const SemanticIndexSnapshot* snapshot = nullptr;
        QStringList includeDirs;
        QHash<QString, QString> defines;
    };

    void bindSignalDeclarations(const AnalysisContext& context, SlangSignalBindings& bindings);
    void setupAnalysisContextFromRecords(
        const QString& fileName,
        const QList<SemanticSymbolRecord>& fileSymbolRecords,
        const SemanticIndexSnapshot* snapshot,
        AnalysisContext& context);
    void ensureRelationshipInfo(const QString& content, AnalysisContext& context);

    void analyzeModuleInstantiations(const QString& content, AnalysisContext& context, int lineMin = -1, int lineMax = -1);
    void analyzeVariableAssignments(const QString& content, AnalysisContext& context, int lineMin = -1, int lineMax = -1);
    void analyzeVariableReferences(const QString& content, AnalysisContext& context, int lineMin = -1, int lineMax = -1);
    void analyzeTaskFunctionCalls(const QString& content, AnalysisContext& context, int lineMin = -1, int lineMax = -1);
    void analyzeAlwaysBlocks(const QString& content, AnalysisContext& context, int lineMin = -1, int lineMax = -1);
    void analyzeSignalDependencies(const QString& content, AnalysisContext& context);

    SemanticSymbolRecord findSymbolRecordByName(
        const QString& symbolName,
        const AnalysisContext& context,
        int lineNumber = -1);
    int findSymbolLocalHandleByName(const QString& symbolName,
                                    const AnalysisContext& context,
                                    int lineNumber = -1);
    int findValueHandle(const SemanticValueReference& reference,
                        const QString& fallbackName, const AnalysisContext& context,
                        int lineNumber);
    QList<QPair<int, QString>> resolveValueAccesses(
        const QList<SemanticValueReference>& references, const QStringList& paths,
        const AnalysisContext& context, int lineNumber);
    QString findContainingModule(int lineNumber, const AnalysisContext& context);
    int getContainingModuleLocalHandle(int lineNumber,
                                       const AnalysisContext& context);

    QVector<RelationshipToAdd>* collectResults = nullptr;
    void addRelationshipWithContext(int fromHandle, int toHandle,
                                  SymbolRelationshipEngine::RelationType type,
                                  const QString& context, int confidence = 100,
                                  const SemanticSourceRange& evidenceRange = {},
                                  const QString& fromAccessPath = {},
                                  const QString& toAccessPath = {},
                                  bool exactValueForward = false);

    void analyzeClockResetRelationships(const QString& content, AnalysisContext& context, int lineMin = -1, int lineMax = -1);
};

#endif // SMARTRELATIONSHIPBUILDER_H
