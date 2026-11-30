#include "smartrelationshipbuilder.h"
#include "semanticindexsnapshot.h"
#include "symboltaxonomy.h"
#include "semanticanalysisinput.h"
#include "semanticrelationshipanchors.h"

namespace {
QString rootNameForAccessPath(const QString& accessPath)
{
    const int dotIndex = accessPath.indexOf(QLatin1Char('.'));
    return dotIndex < 0 ? accessPath : accessPath.left(dotIndex);
}

QStringList accessPathsOrNames(const QStringList& accessPaths,
                               const QStringList& names)
{
    if (!accessPaths.isEmpty())
        return accessPaths;
    return names;
}

QString instanceAccessPath(const QString& instanceName,
                           const SemanticSourceRange& sourceRange)
{
    QString result = instanceName.trimmed();
    if (result.isEmpty())
        result = QStringLiteral("<unnamed>");
    return result + instanceLocationSuffix(sourceRange);
}
}

void SmartRelationshipBuilder::analyzeModuleInstantiations(const QString& content, AnalysisContext& context, int lineMin, int lineMax)
{
    if (!m_slangManager)
        return;

    ensureRelationshipInfo(content, context);
    QSet<QString> emitted;
    for (const ModuleInstantiationInfo& info : std::as_const(context.relationshipInfo.moduleInstantiations)) {
        // lineMin/lineMax are 0-based; info.lineNumber is 1-based
        if (lineMin >= 0 && (info.lineNumber - 1 < lineMin || info.lineNumber - 1 > lineMax))
            continue;

        int moduleTypeHandle = findSymbolLocalHandleByName(info.moduleName, context);
        int ownerModuleHandle =
            getContainingModuleLocalHandle(info.lineNumber, context);
        if (ownerModuleHandle == -1)
            ownerModuleHandle = context.currentModuleLocalHandle;
        if (moduleTypeHandle != -1 && ownerModuleHandle != -1) {
            if (moduleTypeHandle == ownerModuleHandle)
                continue;
            const QString accessPath =
                instanceAccessPath(info.instanceName, info.sourceRange);
            const QString key = QStringLiteral("%1:%2:%3")
                                    .arg(ownerModuleHandle)
                                    .arg(moduleTypeHandle)
                                    .arg(accessPath);
            if (emitted.contains(key))
                continue;
            addRelationshipWithContext(
                ownerModuleHandle,
                moduleTypeHandle,
                SymbolRelationshipEngine::INSTANTIATES,
                QString("Instance: %1 at line %2").arg(info.instanceName).arg(info.lineNumber),
                90,
                info.sourceRange,
                QString(),
                accessPath
            );
            emitted.insert(key);
        }
    }

    // Workspace-wide Slang symbol extraction can resolve cross-file instances even when
    // the single-file relationship parse treats the module type as unknown.
    for (const SemanticSymbolRecord& record : std::as_const(context.fileSymbolRecords)) {
        if (!SymbolTaxonomy::isInstanceDeclaration(
                semanticMetadataForSymbolRecord(record))
            || record.type.rawTypeText.isEmpty()) {
            continue;
        }
        if (lineMin >= 0
            && (record.location.startLine - 1 < lineMin
                || record.location.startLine - 1 > lineMax))
            continue;

        int moduleTypeHandle =
            findSymbolLocalHandleByName(record.type.rawTypeText, context);
        int ownerModuleHandle =
            getContainingModuleLocalHandle(record.location.startLine, context);
        if (ownerModuleHandle == -1)
            ownerModuleHandle = context.currentModuleLocalHandle;
        // An unresolved or recursive declaration still has its own stable instance identity.
        if(moduleTypeHandle==-1 || moduleTypeHandle==ownerModuleHandle)moduleTypeHandle=record.localHandle;
        if (moduleTypeHandle != -1 && ownerModuleHandle != -1) {
            const QString key =
                QStringLiteral("%1:%2:%3")
                    .arg(ownerModuleHandle)
                    .arg(moduleTypeHandle)
                    .arg(instanceAccessPath(
                        record.name,
                        SemanticSourceRange{record.location.fileName,
                                            record.location.startLine,
                                            record.location.startColumn,
                                            record.location.endLine,
                                            record.location.endColumn}));
            if (emitted.contains(key))
                continue;

            const SemanticSourceRange sourceRange{
                record.location.fileName,
                record.location.startLine,
                record.location.startColumn,
                record.location.endLine,
                record.location.endColumn
            };
            addRelationshipWithContext(
                ownerModuleHandle,
                moduleTypeHandle,
                SymbolRelationshipEngine::INSTANTIATES,
                QString("Instance: %1 at line %2")
                    .arg(record.name)
                    .arg(record.location.startLine),
                90,
                sourceRange,
                QString(),
                instanceAccessPath(record.name, sourceRange)
            );
            emitted.insert(key);
        }
    }
}

void SmartRelationshipBuilder::analyzeVariableAssignments(const QString& content, AnalysisContext& context, int lineMin, int lineMax)
{
    if (!m_slangManager)
        return;

    ensureRelationshipInfo(content, context);
    for (const AssignmentInfo& assignment : std::as_const(context.relationshipInfo.assignments)) {
        if (lineMin >= 0 && (assignment.lineNumber - 1 < lineMin || assignment.lineNumber - 1 > lineMax))
            continue;

        int leftVarHandle =
            findValueHandle(assignment.leftReference, assignment.leftName,
                            context, assignment.lineNumber);
        if (leftVarHandle == -1)
            continue;

        const QString leftAccessPath = assignment.leftReference.hasBinding()
            ? assignment.leftReference.accessPath : assignment.leftAccessPath;
        const QStringList rightAccessPaths =
            accessPathsOrNames(assignment.rightAccessPaths,
                               assignment.rightNames);
        for (const auto& [rightVarHandle, rightAccessPath] : resolveValueAccesses(
                 assignment.rightReferences, rightAccessPaths, context, assignment.lineNumber)) {
            if (rightVarHandle != -1 && rightVarHandle != leftVarHandle) {
                addRelationshipWithContext(
                    leftVarHandle,
                    rightVarHandle,
                    SymbolRelationshipEngine::REFERENCES,
                    QString("Assignment at line %1").arg(assignment.lineNumber),
                    85,
                    assignment.sourceRange,
                    leftAccessPath,
                    rightAccessPath
                );

                addRelationshipWithContext(
                    rightVarHandle,
                    leftVarHandle,
                    SymbolRelationshipEngine::ASSIGNS_TO,
                    QString("Assigned to %1 at line %2")
                        .arg(leftAccessPath.isEmpty()
                                 ? assignment.leftName
                                 : leftAccessPath)
                        .arg(assignment.lineNumber),
                    85,
                    assignment.sourceRange,
                    rightAccessPath,
                    leftAccessPath,
                    assignment.exactValueForward
                );
            }
        }
    }
}

void SmartRelationshipBuilder::analyzeVariableReferences(const QString& content, AnalysisContext& context, int lineMin, int lineMax)
{
    if (!m_slangManager)
        return;

    ensureRelationshipInfo(content, context);
    for (const ConditionReferenceInfo& ref : std::as_const(context.relationshipInfo.conditionReferences)) {
        if (lineMin >= 0 && (ref.lineNumber - 1 < lineMin || ref.lineNumber - 1 > lineMax))
            continue;

        const QStringList referenceAccessPaths =
            accessPathsOrNames(ref.symbolAccessPaths, ref.symbolNames);
        for (const auto& [varHandle, referenceAccessPath] : resolveValueAccesses(
                 ref.references, referenceAccessPaths, context, ref.lineNumber)) {
            int ownerModuleHandle =
                getContainingModuleLocalHandle(ref.lineNumber, context);
            if (ownerModuleHandle == -1)
                ownerModuleHandle = context.currentModuleLocalHandle;
            if (varHandle != -1 && ownerModuleHandle != -1) {
                addRelationshipWithContext(
                    ownerModuleHandle,
                    varHandle,
                    SymbolRelationshipEngine::READS_FROM,
                    QString("Condition check at line %1").arg(ref.lineNumber),
                    70,
                    ref.sourceRange,
                    QString(),
                    referenceAccessPath
                );
            }
        }
    }
}

void SmartRelationshipBuilder::analyzeSignalDependencies(const QString& content, AnalysisContext& context)
{
    ensureRelationshipInfo(content,context);
    auto batches = context.relationshipInfo.signalBatches;
    if (!context.relationshipInfo.signalDependencies.isEmpty())
        batches.prepend({context.relationshipInfo.signalDependencies,{},{}});
    for (const auto& batch : std::as_const(batches)) {
        for (const auto& captured : batch.rows) {
            if (checkCancellation(context.currentFileName)) return;
            const int to=findValueHandle(captured.to,{},context,captured.evidence.line);
            if (to<0) continue;
            const int from=findValueHandle(captured.from,{},context,captured.evidence.line);
            auto fact=std::make_shared<SemanticSignalDependency>(batch.concrete(captured.dependency));
            if (from<0) {
                fact->kind=SignalDependencyKind::Coverage;
                fact->boundary=SignalStorageBoundary::Unknown;
                fact->complete=false;
                fact->limitations << QStringLiteral("The dependency source is not present in this snapshot.");
            }
            RelationshipToAdd item{from<0 ? to : from,to,SymbolRelationshipEngine::SIGNAL_DEPENDENCY,
                captured.dependency.processKind,100,captured.evidence,captured.from.accessPath,
                captured.to.accessPath,fact->bitwiseForward,fact};
            if (collectResults) collectResults->append(std::move(item));
        }
    }
}

void SmartRelationshipBuilder::analyzeTaskFunctionCalls(const QString& content, AnalysisContext& context, int lineMin, int lineMax)
{
    if (!m_slangManager)
        return;

    ensureRelationshipInfo(content, context);
    for (const SubroutineCallInfo& call : std::as_const(context.relationshipInfo.subroutineCalls)) {
        if (lineMin >= 0 && (call.lineNumber - 1 < lineMin || call.lineNumber - 1 > lineMax))
            continue;

        const SemanticSymbolRecord taskRecord =
            findSymbolRecordByName(call.subroutineName,
                                   context,
                                   call.lineNumber);
        const int taskHandle = taskRecord.localHandle;
        if (taskHandle == -1)
            continue;

        if (!SymbolTaxonomy::isSubroutineDeclaration(
                semanticMetadataForSymbolRecord(taskRecord)))
            continue;

        int ownerModuleHandle =
            getContainingModuleLocalHandle(call.lineNumber, context);
        if (ownerModuleHandle == -1)
            ownerModuleHandle = context.currentModuleLocalHandle;
        if (ownerModuleHandle != -1) {
            addRelationshipWithContext(
                ownerModuleHandle,
                taskHandle,
                SymbolRelationshipEngine::CALLS,
                QString("Called at line %1").arg(call.lineNumber),
                95,
                call.sourceRange
            );
        }
    }
}

SemanticSymbolRecord SmartRelationshipBuilder::findSymbolRecordByName(
    const QString& symbolName,
    const AnalysisContext& context,
    int lineNumber)
{
    const QString cacheKey =
        QStringLiteral("%1:%2").arg(symbolName).arg(lineNumber);
    const auto cacheIt = context.symbolRecordLookupCache.constFind(cacheKey);
    if (cacheIt != context.symbolRecordLookupCache.constEnd())
        return cacheIt.value();

    auto cacheAndReturn = [&context, &cacheKey](
                              const SemanticSymbolRecord& record) {
        context.symbolRecordLookupCache.insert(cacheKey, record);
        return record;
    };

    QList<SemanticSymbolRecord> candidates =
        context.recordsByName.value(symbolName);
    if (!candidates.isEmpty()) {
        const QString containingModule =
            lineNumber > 0 ? findContainingModule(lineNumber, context) : QString();
        auto score = [&containingModule, &context, lineNumber](
                         const SemanticSymbolRecord& record) {
            int value = 0;
            if (!containingModule.isEmpty()
                && record.owner.name == containingModule) {
                value += 100;
            }
            if (lineNumber > 0
                && record.location.startLine <= lineNumber
                && (record.location.endLine <= 0
                    || record.location.endLine >= lineNumber)) {
                value += 50;
            }
            if (!context.currentModuleName.isEmpty()
                && record.owner.name == context.currentModuleName) {
                value += 10;
            }
            return value;
        };

        SemanticSymbolRecord best = candidates.first();
        int bestScore = score(best);
        for (int i = 1; i < candidates.size(); ++i) {
            const SemanticSymbolRecord& candidate = candidates.at(i);
            const int candidateScore = score(candidate);
            const bool better =
                candidateScore > bestScore
                || (candidateScore == bestScore
                    && candidate.location.startLine < best.location.startLine)
                || (candidateScore == bestScore
                    && candidate.location.startLine == best.location.startLine
                    && candidate.localHandle < best.localHandle);
            if (better) {
                best = candidate;
                bestScore = candidateScore;
            }
        }
        return cacheAndReturn(best);
    }

    if (context.localSymbolHandles.contains(symbolName)) {
        const int localHandle = context.localSymbolHandles.value(symbolName);
        const auto it = context.recordsByLocalHandle.constFind(localHandle);
        if (it != context.recordsByLocalHandle.constEnd())
            return cacheAndReturn(it.value());

        SemanticSymbolRecord record;
        record.localHandle = localHandle;
        record.name = symbolName;
        return cacheAndReturn(record);
    }

    if (context.snapshot) {
        const QList<SemanticSymbolRecord> definitions =
            context.snapshot->findDefinitionRecords(symbolName);
        if (!definitions.isEmpty()) {
            return cacheAndReturn(definitions.first());
        }
    }

    if (!context.snapshot && m_symbolRecordProvider) {
        const QList<SemanticSymbolRecord> records = m_symbolRecordProvider(QString());
        for (const SemanticSymbolRecord& record : records) {
            if (record.name == symbolName)
                return cacheAndReturn(record);
        }
    }

    SemanticSymbolRecord missing;
    missing.localHandle = -1;
    return cacheAndReturn(missing);
}

int SmartRelationshipBuilder::findValueHandle(
    const SemanticValueReference& reference, const QString& fallbackName,
    const AnalysisContext& context, int lineNumber)
{
    if (!reference.hasBinding())
        return findSymbolLocalHandleByName(fallbackName, context, lineNumber);
    if (!reference.isValid() || reference.accessPath.isEmpty())
        return -1;
    const SymbolStableKey captureKey{reference.location.fileName, reference.name,
        SymbolTaxonomy::DeclarationKind::Unknown, reference.declaringScope.toString(),
        reference.location.position, reference.location.length};
    const QString cacheKey = QStringLiteral("capture:") + captureKey.toString();
    const auto cached = context.symbolRecordLookupCache.constFind(cacheKey);
    if (cached != context.symbolRecordLookupCache.cend()) return cached->localHandle;
    const auto candidates = context.snapshot
        ? context.snapshot->getSymbolRecordsByName(reference.name, reference.location.fileName)
        : context.recordsByName.value(reference.name);
    SemanticSymbolRecord match;
    for (const auto& candidate : candidates) {
        if (SemanticInputCapture::pathKey(candidate.location.fileName)
                != SemanticInputCapture::pathKey(reference.location.fileName)
            || candidate.location.position != reference.location.position)
            continue;
        bool sameScope = !reference.declaringScope.isValid();
        auto ownerKey = candidate.owner.stableKey;
        QSet<QString> visited;
        while (!sameScope && ownerKey.isValid() && !visited.contains(ownerKey.toString())) {
            if (ownerKey == reference.declaringScope) { sameScope = true; break; }
            visited.insert(ownerKey.toString());
            SemanticSymbolRecord owner;
            if (context.snapshot) owner = context.snapshot->getSymbolRecordByStableKey(ownerKey);
            else for (const auto& local : context.recordsByName.value(ownerKey.symbolName))
                if (local.stableKey == ownerKey) { owner = local; break; }
            ownerKey = owner.owner.stableKey;
        }
        if (!sameScope) continue;
        if (match.localHandle >= 0 && match.localHandle != candidate.localHandle) {
            match = {}; // Bound but ambiguous references must never become name guesses.
            break;
        }
        match = candidate;
    }
    context.symbolRecordLookupCache.insert(cacheKey, match);
    return match.localHandle;
}

QList<QPair<int, QString>> SmartRelationshipBuilder::resolveValueAccesses(
    const QList<SemanticValueReference>& references, const QStringList& paths,
    const AnalysisContext& context, int lineNumber)
{
    QList<QPair<int, QString>> result;
    if (!references.isEmpty()) {
        for (const auto& reference : references) {
            if (!reference.hasBinding() || reference.accessPath.isEmpty()) continue;
            result.append({findValueHandle(reference, reference.name, context, lineNumber),
                           reference.accessPath});
        }
        return result;
    }
    // Only old facts with no bindings may use the name/path projections.
    for (const auto& path : paths) {
        const QString name = rootNameForAccessPath(path);
        result.append({findSymbolLocalHandleByName(name, context, lineNumber), path});
    }
    return result;
}

int SmartRelationshipBuilder::findSymbolLocalHandleByName(
    const QString& symbolName,
    const AnalysisContext& context,
    int lineNumber)
{
    return findSymbolRecordByName(symbolName, context, lineNumber).localHandle;
}

void SmartRelationshipBuilder::addRelationshipWithContext(int fromHandle, int toHandle,
                                                        SymbolRelationshipEngine::RelationType type,
                                                        const QString& context,
                                                        int confidence,
                                                        const SemanticSourceRange& evidenceRange,
                                                        const QString& fromAccessPath,
                                                        const QString& toAccessPath,
                                                        bool exactValueForward)
{
    if (confidence < confidenceThreshold)
        return;
    if (collectResults) {
        collectResults->append(
            {fromHandle,
             toHandle,
             type,
             context,
             confidence,
             evidenceRange,
             fromAccessPath,
             toAccessPath,
             exactValueForward});
        return;
    }
    if (relationshipEngine)
        relationshipEngine->addRelationship(
            fromHandle, toHandle, type, context, confidence, evidenceRange);
}

int SmartRelationshipBuilder::getContainingModuleLocalHandle(
    int lineNumber,
    const AnalysisContext& context)
{
    const auto cached = context.containingModuleHandleByLine.constFind(lineNumber);
    if (cached != context.containingModuleHandleByLine.constEnd())
        return cached.value();

    int foundHandle = -1;
    int foundStart = -1;
    for (const SemanticSymbolRecord& record
         : std::as_const(context.moduleRecords)) {
        if (record.location.startLine <= lineNumber
            && record.location.endLine >= lineNumber
            && (foundHandle < 0 || record.location.startLine > foundStart)) {
            foundHandle = record.localHandle;
            foundStart = record.location.startLine;
        }
    }
    context.containingModuleHandleByLine.insert(lineNumber, foundHandle);
    return foundHandle;
}

QString SmartRelationshipBuilder::findContainingModule(int lineNumber, const AnalysisContext& context)
{
    int localHandle = getContainingModuleLocalHandle(lineNumber, context);
    if (localHandle < 0)
        return QString();
    const auto it = context.recordsByLocalHandle.constFind(localHandle);
    return it == context.recordsByLocalHandle.constEnd()
        ? QString()
        : it.value().name;
}
