#include "hierarchyservice.h"
#include "semanticanalysisinput.h"
#include <zeroslack/text/pathcase.h>

#include <slang/numeric/SVInt.h>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <functional>

namespace {
QList<SemanticSymbolRecord> designRecords(SemanticIndex* index)
{
    QList<SemanticSymbolRecord> result;
    for (auto kind : {SymbolTaxonomy::DeclarationKind::Module, SymbolTaxonomy::DeclarationKind::Interface,
                      SymbolTaxonomy::DeclarationKind::Instance})
        result.append(index->getSymbolRecordsByDeclarationKind(kind));
    return result;
}

QString reportNotFoundReasonDisplayName(HierarchyReportNotFoundReason reason)
{
    switch (reason) {
    case HierarchyReportNotFoundReason::None:
        return QString();
    case HierarchyReportNotFoundReason::NoRootSymbol:
        return QStringLiteral("no root symbol");
    case HierarchyReportNotFoundReason::NoHierarchy:
        return QStringLiteral("no hierarchy");
    }
    return QStringLiteral("hierarchy report unavailable");
}

QString hierarchyNodePathKey(const HierarchyNode& node)
{
    const QString stableKey = symbolStableKeyText(node.symbolStableKey);
    if (!stableKey.isEmpty())
        return stableKey;
    return QStringLiteral("local:%1").arg(node.symbolRecord.localHandle);
}

QString normalizedDesignHierarchyFileName(const QString& fileName)
{
    if (fileName.isEmpty())
        return QString();
    return QDir::cleanPath(QDir::fromNativeSeparators(QFileInfo(fileName).absoluteFilePath()));
}

bool isDesignModuleDeclaration(const SemanticSymbolRecord& record)
{
    return record.isValid()
        && SymbolTaxonomy::isModuleDeclaration(semanticMetadataForSymbolRecord(record));
}

bool isDesignInterfaceDeclaration(const SemanticSymbolRecord& record)
{
    return record.isValid()
        && semanticMetadataForSymbolRecord(record).declarationKind
               == SymbolTaxonomy::DeclarationKind::Interface;
}

bool isDesignInstanceDeclaration(const SemanticSymbolRecord& record)
{
    return record.isValid()
        && SymbolTaxonomy::isInstanceDeclaration(semanticMetadataForSymbolRecord(record));
}

QString designModuleTypeForInstance(const SemanticSymbolRecord& record,
                                    const QString& fallback = QString())
{
    if (!record.type.resolvedTypeName.isEmpty())
        return record.type.resolvedTypeName;
    if (!record.type.rawTypeText.isEmpty())
        return record.type.rawTypeText.trimmed();
    if (record.type.stableKey.isValid() && !record.type.stableKey.symbolName.isEmpty())
        return record.type.stableKey.symbolName;
    return fallback;
}

void addDesignParticipatingFile(DesignHierarchyReport& report, const QString& fileName)
{
    const QString normalized = normalizedDesignHierarchyFileName(fileName);
    if (!normalized.isEmpty())
        report.participatingFiles.insert(normalized);
}

QSet<QString> designScopeKeys(const QSet<QString>& files)
{
    QSet<QString> result;
    for (const auto& file : files)
        result.insert(SemanticInputCapture::pathKey(file));
    return result;
}

bool designFileScopeContains(const QSet<QString>& fileScope,
                             const QString& fileName)
{
    if (fileScope.isEmpty())
        return true;
    return fileScope.contains(SemanticInputCapture::pathKey(fileName));
}

QStringList uniqueSortedStringList(QSet<QString> values)
{
    QStringList result = values.values();
    std::sort(result.begin(), result.end(), [](const QString& lhs, const QString& rhs) {
        return QString::compare(lhs, rhs, Qt::CaseInsensitive) < 0;
    });
    return result;
}

void appendDesignModuleRecord(
    QHash<QString, SemanticSymbolRecord>* modulesByName,
    QList<SemanticSymbolRecord>* modules,
    const SemanticSymbolRecord& record,
    const QSet<QString>& fileScope = {})
{
    if (!modulesByName || !modules)
        return;
    if (!isDesignModuleDeclaration(record) || record.name.isEmpty())
        return;
    if (!designFileScopeContains(fileScope, record.location.fileName))
        return;

    const auto existing = modulesByName->constFind(record.name);
    if (existing != modulesByName->constEnd()) {
        const SemanticSymbolRecord& existingRecord = existing.value();
        if (existingRecord.location.startLine > 0
            && (record.location.startLine <= 0
                || existingRecord.location.startLine <= record.location.startLine)) {
            return;
        }
        for (SemanticSymbolRecord& module : *modules) {
            if (module.name == record.name) {
                module = record;
                break;
            }
        }
        modulesByName->insert(record.name, record);
        return;
    }

    modulesByName->insert(record.name, record);
    modules->append(record);
}

QSet<QString> designInterfaceNames(const QList<SemanticSymbolRecord>& records,
                                   const QSet<QString>& fileScope = {})
{
    QSet<QString> names;
    for (const SemanticSymbolRecord& record : records) {
        if (!isDesignInterfaceDeclaration(record) || record.name.isEmpty())
            continue;
        if (!designFileScopeContains(fileScope, record.location.fileName))
            continue;
        names.insert(record.name.trimmed());
    }
    return names;
}

QString designModuleTypeForRelationship(
    const RelationshipResult& relationship)
{
    const SemanticSymbolRecord targetRecord = relationship.toSymbolRecord;
    const bool targetIsModule = isDesignModuleDeclaration(targetRecord);
    QString moduleType = targetIsModule
        ? targetRecord.name
        : designModuleTypeForInstance(targetRecord,
                                      relationship.toStableKey.symbolName);
    if (moduleType.isEmpty())
        moduleType = targetRecord.name;
    return moduleType;
}

bool designRelationshipTargetsInterfaceLike(
    const RelationshipResult& relationship,
    const QSet<QString>& interfaceNames)
{
    const SemanticSymbolRecord targetRecord = relationship.toSymbolRecord;
    if (isDesignInterfaceDeclaration(targetRecord))
        return true;
    const SemanticSymbolTypeReference type = targetRecord.type;
    if (type.resolvedTypeKind == SymbolTaxonomy::DeclarationKind::Interface
        || type.stableKey.declarationKind
               == SymbolTaxonomy::DeclarationKind::Interface) {
        return true;
    }
    const QString resolved = type.resolvedTypeName.trimmed();
    if (!resolved.isEmpty() && interfaceNames.contains(resolved))
        return true;
    const QString rawInterface =
        SymbolTaxonomy::interfaceTypeName(type.rawTypeText.trimmed());
    if (!rawInterface.isEmpty() && interfaceNames.contains(rawInterface))
        return true;
    const QString moduleType =
        SymbolTaxonomy::interfaceTypeName(
            designModuleTypeForRelationship(relationship).trimmed());
    return !moduleType.isEmpty() && interfaceNames.contains(moduleType);
}

QString designAccessPathDisplayName(const QString& accessPath)
{
    const int suffix = accessPath.lastIndexOf(QLatin1Char('@'));
    if (suffix > 0)
        return accessPath.left(suffix);
    return accessPath;
}

QString designInstanceNameForRelationship(
    const RelationshipResult& relationship,
    const SemanticSymbolRecord& targetRecord,
    bool targetIsInstance,
    const QString& moduleType)
{
    const QString accessName =
        designAccessPathDisplayName(relationship.toAccessPath).trimmed();
    if (!accessName.isEmpty())
        return accessName;
    if (targetIsInstance && !targetRecord.name.isEmpty())
        return targetRecord.name;
    if (!targetRecord.name.isEmpty()
        && !isDesignModuleDeclaration(targetRecord)) {
        return targetRecord.name;
    }
    return moduleType;
}

QString designRelationshipFileName(
    const RelationshipResult& relationship,
    const SemanticSymbolRecord& targetRecord)
{
    if (!relationship.evidenceRange.fileName.isEmpty())
        return relationship.evidenceRange.fileName;
    return targetRecord.location.fileName;
}

int designRelationshipLine(
    const RelationshipResult& relationship,
    const SemanticSymbolRecord& targetRecord)
{
    return relationship.evidenceRange.line > 0
        ? relationship.evidenceRange.line
        : targetRecord.location.startLine;
}

int designRelationshipColumn(
    const RelationshipResult& relationship,
    const SemanticSymbolRecord& targetRecord)
{
    return relationship.evidenceRange.column > 0
        ? relationship.evidenceRange.column
        : targetRecord.location.startColumn;
}

bool designRelationshipLess(const RelationshipResult& lhs,
                            const RelationshipResult& rhs)
{
    const QString leftFile =
        designRelationshipFileName(lhs, lhs.toSymbolRecord);
    const QString rightFile =
        designRelationshipFileName(rhs, rhs.toSymbolRecord);
    const int fileCompare =
        QString::compare(leftFile, rightFile, Qt::CaseInsensitive);
    if (fileCompare != 0)
        return fileCompare < 0;

    const int leftLine =
        designRelationshipLine(lhs, lhs.toSymbolRecord);
    const int rightLine =
        designRelationshipLine(rhs, rhs.toSymbolRecord);
    if (leftLine != rightLine)
        return leftLine < rightLine;

    const int leftColumn =
        designRelationshipColumn(lhs, lhs.toSymbolRecord);
    const int rightColumn =
        designRelationshipColumn(rhs, rhs.toSymbolRecord);
    if (leftColumn != rightColumn)
        return leftColumn < rightColumn;

    return QString::compare(lhs.toAccessPath,
                            rhs.toAccessPath,
                            Qt::CaseInsensitive) < 0;
}
}

QList<HierarchyNode> HierarchyService::getHierarchy(const HierarchyQuery& query) const
{
    const HierarchyQuery normalized = normalizedQuery(query);
    const SemanticSymbolRecord rootRecord = resolveSubjectSymbolRecord(normalized);
    const SymbolStableKey rootStableKey = rootRecord.stableKey;
    if (!rootStableKey.isValid())
        return {};

    const int maxDepth = normalized.maxDepth < 0 ? 0 : normalized.maxDepth;
    QList<HierarchyNode> result;
    struct WorkItem {
        HierarchyNode node;
        QSet<QString> path;
    };
    QList<WorkItem> queue;
    QSet<QString> emittedEdges;
    int nextNodeId = 0;

    HierarchyNode root;
    root.symbolRecord = rootRecord;
    root.symbolStableKey = rootStableKey;
    root.depth = 0;
    root.nodeId = nextNodeId++;
    root.parentNodeId = -1;
    root.direction = normalized.direction;
    fillDisplayMetadata(root);
    WorkItem rootItem;
    rootItem.node = root;
    rootItem.path.insert(hierarchyNodePathKey(root));
    queue.append(rootItem);

    while (!queue.isEmpty()) {
        const WorkItem current = queue.takeFirst();
        result.append(current.node);

        if (current.node.depth >= maxDepth)
            continue;

        auto appendNext = [&](QList<HierarchyNode> nextNodes,
                              HierarchyQuery::Direction edgeDirection) {
            for (HierarchyNode child : nextNodes) {
                if (!child.symbolStableKey.isValid()
                    && child.symbolRecord.localHandle < 0) {
                    continue;
                }
                const QString childPathKey = hierarchyNodePathKey(child);
                if (current.path.contains(childPathKey))
                    continue;

                const QString edgeKey = QStringLiteral("%1:%2:%3:%4")
                    .arg(current.node.nodeId)
                    .arg(static_cast<int>(edgeDirection))
                    .arg(static_cast<int>(child.viaType))
                    .arg(childPathKey);
                if (emittedEdges.contains(edgeKey))
                    continue;
                emittedEdges.insert(edgeKey);

                child.depth = current.node.depth + 1;
                child.parentStableKey = current.node.symbolStableKey;
                child.nodeId = nextNodeId++;
                child.parentNodeId = current.node.nodeId;
                child.direction = edgeDirection;
                fillDisplayMetadata(child);

                WorkItem childItem;
                childItem.node = child;
                childItem.path = current.path;
                childItem.path.insert(childPathKey);
                queue.append(childItem);
            }
        };

        HierarchyQuery childQuery = normalized;
        childQuery.symbolStableKey = current.node.symbolStableKey;
        if (normalized.direction == HierarchyQuery::Children
            || normalized.direction == HierarchyQuery::Both) {
            appendNext(getChildren(childQuery), HierarchyQuery::Children);
        }
        if (normalized.direction == HierarchyQuery::Parents
            || normalized.direction == HierarchyQuery::Both) {
            appendNext(getParents(childQuery), HierarchyQuery::Parents);
        }
    }

    return result;
}

HierarchyReport HierarchyService::getHierarchyReport(const HierarchyQuery& query) const
{
    const HierarchyQuery normalized = normalizedQuery(query);
    HierarchyReport report;
    report.rootSymbolRecord = resolveSubjectSymbolRecord(normalized);
    report.rootStableKey = report.rootSymbolRecord.stableKey;
    if (!report.rootStableKey.isValid()) {
        report.notFoundReason = HierarchyReportNotFoundReason::NoRootSymbol;
        report.notFoundReasonDisplayName =
            reportNotFoundReasonDisplayName(report.notFoundReason);
        return report;
    }

    HierarchyQuery resolvedQuery = normalized;
    if (!resolvedQuery.symbolStableKey.isValid())
        resolvedQuery.symbolStableKey = report.rootStableKey;
    report.nodes = getHierarchy(resolvedQuery);
    report.totalCount = report.nodes.size();
    QMap<HierarchyQuery::Direction, int> rootDirectionGroupIndexes;
    for (const HierarchyNode& node : report.nodes) {
        report.depthCounts[node.depth]++;
        if (node.depth <= 0)
            continue;
        report.directionCounts[node.direction]++;
        report.typeCounts[node.viaType]++;
        if (node.parentNodeId == 0) {
            report.rootDirectionCounts[node.direction]++;
            if (!rootDirectionGroupIndexes.contains(node.direction)) {
                HierarchyRootDirectionGroup group;
                group.direction = node.direction;
                group.displayName = directionDisplayName(node.direction);
                rootDirectionGroupIndexes.insert(node.direction,
                                                 report.rootDirectionGroups.size());
                report.rootDirectionGroups.append(group);
            }
            HierarchyRootDirectionGroup& group =
                report.rootDirectionGroups[rootDirectionGroupIndexes.value(node.direction)];
            group.nodes.append(node);
            group.count++;
        }
    }
    if (report.totalCount <= 1) {
        report.notFoundReason = HierarchyReportNotFoundReason::NoHierarchy;
        report.notFoundReasonDisplayName =
            reportNotFoundReasonDisplayName(report.notFoundReason);
    } else {
        report.notFoundReason = HierarchyReportNotFoundReason::None;
    }
    return report;
}

QStringList HierarchyService::modulesDefinedInFile(const QString& fileName) const
{
    const PathCase::Scope directoryModes;
    const QString normalizedFileName = SemanticInputCapture::pathKey(fileName);
    if (normalizedFileName.isEmpty())
        return {};

    QSet<QString> moduleNames;
    const QList<SemanticSymbolRecord> records = designRecords(semanticIndex());
    for (const SemanticSymbolRecord& record : records) {
        if (!isDesignModuleDeclaration(record))
            continue;
        if (SemanticInputCapture::pathKey(record.location.fileName) != normalizedFileName)
            continue;
        if (!record.name.isEmpty())
            moduleNames.insert(record.name);
    }
    return uniqueSortedStringList(moduleNames);
}

QString HierarchyService::inferDesignTopModule() const
{
    const QStringList modules = inferDesignTopModules();
    return modules.isEmpty() ? QString() : modules.first();
}

QString HierarchyService::inferDesignTopModule(
    const QSet<QString>& fileScope) const
{
    const QStringList modules = inferDesignTopModules(fileScope);
    return modules.isEmpty() ? QString() : modules.first();
}

QStringList HierarchyService::inferDesignTopModules() const
{
    return inferDesignTopModules({});
}

QStringList HierarchyService::inferDesignTopModules(
    const QSet<QString>& files) const
{
    const PathCase::Scope directoryModes;
    const auto fileScope = designScopeKeys(files);
    QHash<QString, SemanticSymbolRecord> modulesByName;
    QList<SemanticSymbolRecord> modules;
    const QList<SemanticSymbolRecord> records = designRecords(semanticIndex());
    const QSet<QString> interfaceNames = designInterfaceNames(records, fileScope);
    for (const SemanticSymbolRecord& record : records)
        appendDesignModuleRecord(&modulesByName, &modules, record, fileScope);

    if (modules.isEmpty())
        return {};

    QSet<QString> instantiatedModules;
    QHash<QString, QStringList> childrenByModule;
    for (const SemanticSymbolRecord& module : modules) {
        if (!module.stableKey.isValid())
            continue;

        RelationshipQuery relationshipQuery;
        relationshipQuery.symbolStableKey = module.stableKey;
        relationshipQuery.outgoing = true;
        relationshipQuery.types = {SymbolRelationshipEngine::INSTANTIATES};
        const QList<RelationshipResult> relationships =
            relationshipService.findRelationships(relationshipQuery);
        for (const RelationshipResult& relationship : relationships) {
            if (designRelationshipTargetsInterfaceLike(relationship,
                                                       interfaceNames)) {
                continue;
            }
            const QString moduleType =
                designModuleTypeForRelationship(relationship);
            if (moduleType.isEmpty() || !modulesByName.contains(moduleType))
                continue;
            if (moduleType == module.name)
                continue;

            instantiatedModules.insert(moduleType);
            childrenByModule[module.name].append(moduleType);
        }
    }

    struct Subtree {
        slang::SVInt count;
        bool acyclic;
    };
    QHash<QString, slang::SVInt> acyclicCounts;
    QSet<QString> active;
    std::function<Subtree(const QString&)> subtreeSize;
    subtreeSize = [&](const QString& moduleName) -> Subtree {
        const auto cached = acyclicCounts.constFind(moduleName);
        if (cached != acyclicCounts.cend())
            return {cached.value(), true};
        if (active.contains(moduleName))
            return {0u, false};
        active.insert(moduleName);
        Subtree result{slang::SVInt(64, 1, false), true};
        for (const QString& child : childrenByModule.value(moduleName)) {
            const auto branch = subtreeSize(child);
            // Count each instance edge, including repeated instances of the same type.
            const auto bits = std::max(result.count.getActiveBits(), branch.count.getActiveBits()) + 1;
            if (bits > result.count.getBitWidth())
                result.count = result.count.extend(bits, false);
            result.count += branch.count;
            result.acyclic = result.acyclic && branch.acyclic;
        }
        active.remove(moduleName);
        // A cycle cut uses the current ancestors and cannot serve another path.
        if (result.acyclic)
            acyclicCounts.insert(moduleName, result.count);
        return result;
    };

    struct Candidate {
        QString name;
        QString fileName;
        int line = 0;
        qsizetype childCount = 0;
        slang::SVInt subtreeCount;
        bool topLike = false;
    };

    QList<Candidate> candidates;
    auto appendCandidate = [&](const SemanticSymbolRecord& module) {
        Candidate candidate;
        candidate.name = module.name;
        candidate.fileName = normalizedDesignHierarchyFileName(
            module.location.fileName);
        candidate.line = module.location.startLine;
        candidate.childCount = childrenByModule.value(module.name).size();
        candidate.subtreeCount = subtreeSize(module.name).count;
        candidate.topLike =
            module.name.contains(QStringLiteral("top"), Qt::CaseInsensitive);
        candidates.append(candidate);
    };

    for (const SemanticSymbolRecord& module : modules) {
        if (!instantiatedModules.contains(module.name))
            appendCandidate(module);
    }
    if (candidates.isEmpty()) {
        for (const SemanticSymbolRecord& module : modules)
            appendCandidate(module);
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& lhs, const Candidate& rhs) {
        if (lhs.subtreeCount != rhs.subtreeCount)
            return bool(lhs.subtreeCount > rhs.subtreeCount);
        if (lhs.childCount != rhs.childCount)
            return lhs.childCount > rhs.childCount;
        if (lhs.topLike != rhs.topLike)
            return lhs.topLike;
        const int nameCompare =
            QString::compare(lhs.name, rhs.name, Qt::CaseInsensitive);
        if (nameCompare != 0)
            return nameCompare < 0;
        const int fileCompare =
            QString::compare(lhs.fileName, rhs.fileName, Qt::CaseInsensitive);
        if (fileCompare != 0)
            return fileCompare < 0;
        return lhs.line < rhs.line;
    });

    QStringList result;
    result.reserve(candidates.size());
    for (const Candidate& candidate : std::as_const(candidates))
        result.append(candidate.name);
    return result;
}

DesignHierarchyReport HierarchyService::getDesignHierarchyReport(const QString& topModule) const
{
    return getDesignHierarchyReport(QStringList{topModule}, topModule);
}

DesignHierarchyReport HierarchyService::getDesignHierarchyReport(
    const QString& topModule,
    const QSet<QString>& fileScope) const
{
    return getDesignHierarchyReport(QStringList{topModule}, topModule, fileScope);
}

DesignHierarchyReport HierarchyService::getDesignHierarchyReport(
    const QStringList& topModules,
    const QString& selectedTopModule) const
{
    return getDesignHierarchyReport(topModules, selectedTopModule, {});
}

DesignHierarchyReport HierarchyService::getDesignHierarchyReport(
    const QStringList& topModules,
    const QString& selectedTopModule,
    const QSet<QString>& fileScope) const
{
    QList<DesignHierarchyRoot> roots;
    for (const auto& name : topModules) roots << DesignHierarchyRoot{name, name, name, {}, true};
    auto report = explicitDesignHierarchy(roots, selectedTopModule, fileScope);
    if (selectedTopModule.isEmpty())
        for (auto& node : report.nodes) node.inSelectedTop = true;
    return report;
}

DesignHierarchyReport HierarchyService::explicitDesignHierarchy(
    const QList<DesignHierarchyRoot>& roots, const QString& activeProjectId,
    const QSet<QString>& files) const
{
    const PathCase::Scope directoryModes;
    const auto fileScope = designScopeKeys(files);
    DesignHierarchyReport report;
    report.snapshotGeneration = semanticIndex()->snapshotRevision();
    QHash<QString, QList<SemanticSymbolRecord>> definitions;
    QHash<QString, QList<SemanticSymbolRecord>> instanceDeclarations;
    const auto records = designRecords(semanticIndex());
    const QSet<QString> interfaceNames = designInterfaceNames(records, fileScope);
    for (const auto& record : records) {
        if(isDesignInstanceDeclaration(record))instanceDeclarations[record.owner.name].append(record);
        if (!isDesignModuleDeclaration(record) || !designFileScopeContains(fileScope, record.location.fileName)) continue;
        auto& matches = definitions[record.name];
        bool duplicate = false;
        for (const auto& old : matches) duplicate |= old.stableKey == record.stableKey;
        if (!duplicate) matches << record;
    }
    const QString selectedTop = activeProjectId;
    int nextNodeId = 0;
    auto nextId = [&]() {
        return QString::number(nextNodeId++);
    };

    auto addParticipatingFile = [&](const QString& fileName, bool inSelectedTop) {
        if (selectedTop.isEmpty() || inSelectedTop)
            addDesignParticipatingFile(report, fileName);
    };

    QSet<QString> unresolvedModules;
    QSet<QString> emittedEdges;
    std::function<void(const SemanticSymbolRecord&,
                       const QString&,
                       const QString&,
                       const QString&,
                       const QString&,
                       bool,
                       QSet<QString>)> appendChildren;
    appendChildren = [&](const SemanticSymbolRecord& parentModule,
                         const QString& parentNodeId,
                         const QString& rootNodeId,
                         const QString& rootModule,
                         const QString& parentInstancePath,
                         bool inSelectedTop,
                         QSet<QString> modulePath) {
        if (!parentModule.stableKey.isValid())
            return;

        const QString modulePathKey = parentModule.stableKey.toString();
        if (!modulePathKey.isEmpty())
            modulePath.insert(modulePathKey);

        RelationshipQuery relationshipQuery;
        relationshipQuery.symbolStableKey = parentModule.stableKey;
        relationshipQuery.outgoing = true;
        relationshipQuery.types = {SymbolRelationshipEngine::INSTANTIATES};
        QList<RelationshipResult> relationships =
            relationshipService.findRelationships(relationshipQuery);
        std::sort(relationships.begin(), relationships.end(), designRelationshipLess);

        for (const RelationshipResult& relationship : relationships) {
            const SemanticSymbolRecord targetRecord = relationship.toSymbolRecord;
            if (!targetRecord.isValid())
                continue;
            if (designRelationshipTargetsInterfaceLike(relationship,
                                                       interfaceNames)) {
                continue;
            }

            const bool targetIsInstance = isDesignInstanceDeclaration(targetRecord);
            QString moduleType = designModuleTypeForRelationship(relationship);
            auto candidates = definitions.value(moduleType);
            const SemanticSymbolRecord definitionRecord = candidates.size() == 1 ? candidates.first() : SemanticSymbolRecord{};
            if (moduleType.isEmpty())
                continue;

            const QString instanceName =
                designInstanceNameForRelationship(relationship,
                                                  targetRecord,
                                                  targetIsInstance,
                                                  moduleType);
            const QString instanceFile =
                normalizedDesignHierarchyFileName(
                    designRelationshipFileName(relationship, targetRecord));
            const int instanceLine =
                designRelationshipLine(relationship, targetRecord);
            const int instanceColumn =
                designRelationshipColumn(relationship, targetRecord);
            const bool actualParent=parentModule.presentation.elaboratedInstancePaths.contains(parentInstancePath);
            QStringList instancePaths;
            if(actualParent){
                for(const auto& declaration:instanceDeclarations.value(parentModule.name)){
                    if(declaration.name!=instanceName || declaration.location.startLine!=instanceLine
                        || (instanceColumn>0 && declaration.location.startColumn!=instanceColumn)
                        || SemanticInputCapture::pathKey(declaration.location.fileName) != SemanticInputCapture::pathKey(instanceFile)) continue;
                    for(const auto& path:declaration.presentation.elaboratedInstancePaths)
                        if(path.startsWith(parentInstancePath+QLatin1Char('.')))instancePaths.append(path);
                }
                instancePaths.removeDuplicates();
                // A declared generate branch absent from this exact specialization is not an instance.
                if(instancePaths.isEmpty())continue;
            }else instancePaths.append(parentInstancePath+QLatin1Char('.')+instanceName);
            const QString relationshipKey =
                semanticRelationshipStableKeyText(relationship.relationship);
            const QString edgeKey = relationshipKey.isEmpty()
                ? QStringLiteral("%1:%2:%3:%4:%5:%6")
                      .arg(parentNodeId,
                           instanceName,
                           moduleType,
                           instanceFile,
                           QString::number(instanceLine),
                           QString::number(instanceColumn))
                : QStringLiteral("%1:%2").arg(parentNodeId, relationshipKey);
            if (emittedEdges.contains(edgeKey))
                continue;
            emittedEdges.insert(edgeKey);

            for(const auto& instancePath:instancePaths){
            DesignHierarchyNode node;
            node.id = nextId();
            node.parentId = parentNodeId;
            node.rootId = rootNodeId;
            node.rootModule = rootModule;
            node.instanceName = actualParent ? instancePath.mid(parentInstancePath.size()+1) : instanceName;
            node.instancePath = instancePath;
            node.moduleType = moduleType;
            node.instanceFile = instanceFile;
            node.instanceLine = instanceLine;
            node.instanceColumn = instanceColumn;
            node.inSelectedTop = inSelectedTop;
            if (definitionRecord.isValid()) {
                node.definitionFile =
                    normalizedDesignHierarchyFileName(definitionRecord.location.fileName);
                node.definitionLine = definitionRecord.location.startLine;
                node.definitionColumn = definitionRecord.location.startColumn;
                addParticipatingFile(instanceFile, inSelectedTop);
                addParticipatingFile(definitionRecord.location.fileName, inSelectedTop);
            } else {
                node.unresolved = true;
                node.unresolvedReason = candidates.size() > 1 ? QStringLiteral("multiple module definitions; select an unambiguous build scope") : QStringLiteral("module definition not found");
                if (!moduleType.isEmpty())
                    unresolvedModules.insert(moduleType);
                addParticipatingFile(instanceFile, inSelectedTop);
            }
            report.nodes.append(node);

            if (!definitionRecord.isValid())
                continue;

            const QString childPathKey = definitionRecord.stableKey.toString();
            if ((!actualParent && !childPathKey.isEmpty() && modulePath.contains(childPathKey))
                || report.nodes.size()>=4096 || instancePath.count(QLatin1Char('.'))>=128) {
                DesignHierarchyNode& cyclicNode = report.nodes.last();
                cyclicNode.unresolved = true;
                cyclicNode.unresolvedReason = actualParent ? QStringLiteral("hierarchy display limit reached") : QStringLiteral("cyclic instantiation");
                unresolvedModules.insert(moduleType);
                continue;
            }
            appendChildren(definitionRecord,
                           node.id,
                           rootNodeId,
                           rootModule,
                           node.instancePath,
                           inSelectedTop,
                           modulePath);
            }
        }
    };

    for (const auto& root : roots) {
        auto candidates = definitions.value(root.module);
        if (root.file.isEmpty() && !QUuid(root.projectId).isNull()) candidates.clear();
        if (!root.file.isEmpty()) {
            const auto file = SemanticInputCapture::pathKey(root.file);
            candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [&](const auto& record) {
                return SemanticInputCapture::pathKey(record.location.fileName) != file;
            }), candidates.end());
        }
        const bool inSelectedTop = root.projectId == activeProjectId;
        const SemanticSymbolRecord topRecord = candidates.size() == 1 ? candidates.first() : SemanticSymbolRecord{};
        DesignHierarchyNode topNode;
        topNode.id = nextId();
        topNode.rootId = topNode.id;
        topNode.rootModule = root.module;
        topNode.projectId = root.projectId;
        topNode.projectName = root.name;
        topNode.expanded = root.expanded;
        topNode.instanceName = topNode.instancePath = topNode.moduleType = root.module;
        topNode.definitionFile = topRecord.isValid() ? normalizedDesignHierarchyFileName(topRecord.location.fileName) : root.file;
        topNode.definitionLine = topRecord.location.startLine;
        topNode.definitionColumn = topRecord.location.startColumn;
        topNode.isTop = true;
        topNode.inSelectedTop = inSelectedTop;
        if (!topRecord.isValid()) {
            topNode.unresolved = true;
            topNode.unresolvedReason = candidates.size() > 1
                ? QStringLiteral("Multiple definitions match this module; choose its source explicitly.")
                : QStringLiteral("The saved module definition is missing or has not been parsed. Its identity was retained.");
        }
        report.nodes.append(topNode);
        report.rootModules << root.module;
        if (report.topModule.isEmpty()) report.topModule = root.module;
        if (inSelectedTop) report.selectedTopModule = report.topModule = root.module;
        if (!topRecord.isValid()) { unresolvedModules.insert(root.module); continue; }
        addParticipatingFile(topRecord.location.fileName, inSelectedTop);
        const auto firstChild = report.nodes.size();
        appendChildren(topRecord,
                       topNode.id,
                       topNode.id,
                       topRecord.name,
                       topNode.instancePath,
                       inSelectedTop,
                       {});
        for (qsizetype i = firstChild; i < report.nodes.size(); ++i) report.nodes[i].projectId = root.projectId;
    }
    report.unresolvedModules = uniqueSortedStringList(unresolvedModules);
    return report;
}
