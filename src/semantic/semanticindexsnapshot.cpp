#include "semanticindexsnapshot.h"
#include "semanticdependencygraph.h"
#include "semanticrelationshiprows.h"
#include "semanticrelationshipanchors.h"
#include "semanticanalysisinput.h"
#include "diagnosticpublicationpolicy.h"
#include <zeroslack/documents/editorfileidentity.h>
#include <QQueue>
#include <algorithm>
#include <tuple>
#include <utility>

namespace {
QString fileKey(const QString& path) { return SemanticInputCapture::pathKey(path); }
QString recordIdentity(const SemanticSymbolRecord& record)
{
    QString key;
    const QStringList fields{fileKey(record.location.fileName), record.name,
        QString::number(int(record.declarationKind)), record.stableKey.ownerScope,
        record.type.resolvedTypeName};
    for (const QString& field : fields)
        key += QString::number(field.size()) + ':' + field;
    return key;
}
QString relationshipOwner(const SemanticRelationship& relationship)
{
    if (!relationship.evidenceRange.fileName.isEmpty())
        return fileKey(relationship.evidenceRange.fileName);
    if (!relationship.fromStableKey.fileName.isEmpty())
        return fileKey(relationship.fromStableKey.fileName);
    return fileKey(relationship.toStableKey.fileName);
}
QString endpointKey(const SemanticRelationship& relationship)
{
    return QStringLiteral("%1:%2:%3").arg(relationship.fromId)
        .arg(relationship.toId).arg(int(relationship.type));
}

// Same evidence fields as semanticRelationshipStableKeyText. Both endpoints
// have already been resolved to this snapshot's canonical handles.
auto edgeIdentity(const SemanticRelationship& edge)
{
    return std::tie(edge.fromId, edge.toId, edge.type, edge.fromAccessPath,
                    edge.toAccessPath, edge.exactValueForward);
}
auto signalIdentity(const SemanticRelationship& edge)
{
    const auto& fact = *edge.signalDependency;
    const auto& where = edge.evidenceRange;
    return std::tie(fact.kind, fact.boundary, fact.referenceRole,
                    where.fileName, where.line, where.column, where.endLine, where.endColumn);
}
auto contextIdentity(const SemanticSignalDependency& fact)
{
    return std::tie(fact.fromInstance,fact.toInstance,fact.fromObject,fact.toObject,fact.processId);
}
auto bitIdentity(const SignalBitRange& bits)
{
    return std::tuple{bits.known, bits.known ? bits.low : 0, bits.known ? bits.high : 0};
}
struct BoundEdgeKey {
    const SemanticRelationship* edge;
    bool includeContext = true;
    bool operator==(const BoundEdgeKey& other) const
    {
        const auto& a = *edge;
        const auto& b = *other.edge;
        if (includeContext != other.includeContext || edgeIdentity(a) != edgeIdentity(b)
            || bool(a.signalDependency) != bool(b.signalDependency))
            return false;
        if (!a.signalDependency) return true;
        return (!includeContext || contextIdentity(*a.signalDependency) == contextIdentity(*b.signalDependency))
            && signalIdentity(a) == signalIdentity(b)
            && bitIdentity(a.signalDependency->fromBits) == bitIdentity(b.signalDependency->fromBits)
            && bitIdentity(a.signalDependency->toBits) == bitIdentity(b.signalDependency->toBits);
    }
    friend size_t qHash(BoundEdgeKey key, size_t seed = 0) noexcept
    {
        const auto hashTuple = [](size_t base, const auto& fields) {
            return std::apply([base](const auto&... values) { return qHashMulti(base, values...); }, fields);
        };
        const auto& edge = *key.edge;
        seed = hashTuple(seed, edgeIdentity(edge));
        if (!edge.signalDependency) return seed;
        if (key.includeContext) seed = hashTuple(seed,contextIdentity(*edge.signalDependency));
        seed = hashTuple(seed, signalIdentity(edge));
        seed = hashTuple(seed, bitIdentity(edge.signalDependency->fromBits));
        return hashTuple(seed, bitIdentity(edge.signalDependency->toBits));
    }
};

template<class Key>
void changeMembership(SemanticShardDirectory<Key, QSet<QString>>& directory,
                      const Key& key, const QString& file, bool add)
{
    if (!add && !directory.contains(key))
        return;
    directory.mutate(key, [&](QSet<QString>& files) {
        if (add)
            files.insert(file);
        else
            files.remove(file);
        return !files.isEmpty();
    });
}
}

SemanticIndexSnapshot::SemanticIndexSnapshot() = default;

SemanticIndexSnapshot SemanticIndexSnapshot::withDependencyGraph(const SemanticDependencyGraph& graph) const
{
    auto result = *this;
    result.m_dependencies = std::make_shared<const SemanticDependencyGraph>(graph);
    result.m_hierarchyCache = std::make_shared<HierarchyCache>();
    return result;
}

SemanticIndexSnapshot SemanticIndexSnapshot::fromSymbolRecords(
    QList<SemanticSymbolRecord> records, QList<SemanticRelationship> relationships,
    QList<SemanticDiagnostic> diagnostics, QHash<QString, QString> contents)
{
    SemanticIndexSnapshot result;
    QHash<QString, QList<SemanticSymbolRecord>> grouped;
    QStringList files;
    QSet<int> used;
    for (const auto& record : records)
        result.m_nextHandle = qMax(result.m_nextHandle, record.localHandle + 1);
    QString previousSpelling;
    QString file;
    for (auto& record : records) {
        if (record.location.fileName != previousSpelling) {
            previousSpelling = record.location.fileName;
            file = fileKey(previousSpelling);
        }
        if (!grouped.contains(file))
            files.append(file);
        if (record.localHandle < 0 || used.contains(record.localHandle))
            record.localHandle = result.m_nextHandle++;
        used.insert(record.localHandle);
        grouped[file].append(std::move(record));
    }
    for (const QString& file : files)
        result.replaceSymbolShard(file, grouped.value(file));
    const auto contentIdentities = EditorFileIdentity::lookupKeys(contents.keys());
    for (auto it = contents.cbegin(); it != contents.cend(); ++it) {
        const QString file = fileKey(it.key());
        result.replaceFileContent(file, it.value(), contentIdentities.value(it.key()));
        // Empty source files still own inputs and diagnostics and must be
        // visible to subsequent scope removal just like files with symbols.
        if (!result.m_symbolsByFile.contains(file))
            result.replaceSymbolShard(file, {});
    }
    for (const auto& diagnostic : diagnostics)
        result.m_rawDiagnosticsByFile[fileKey(diagnostic.fileName)].append(diagnostic);
    return result.withAdditionalRelationships(relationships);
}

void SemanticIndexSnapshot::removeFileContent(const QString& file)
{
    const auto alias = m_contentIdentityByAlias.constFind(file);
    if (alias != m_contentIdentityByAlias.cend()) {
        const QString identity = alias.value();
        m_contentIdentityByAlias.remove(file);
        auto keys = m_contentAliasesByIdentity.find(identity);
        if (keys != m_contentAliasesByIdentity.end()) {
            keys->remove(file);
            if (keys->isEmpty())
                m_contentAliasesByIdentity.erase(keys);
        }
    }
    m_fileContents.remove(file);
}

void SemanticIndexSnapshot::replaceFileContent(
    const QString& file, const QString& text, const QString& identity)
{
    removeFileContent(file);
    m_fileContents.insert(file, text);
    if (!identity.isEmpty() && identity != file) {
        m_contentIdentityByAlias.insert(file, identity);
        m_contentAliasesByIdentity[identity].insert(file);
    }
}

void SemanticIndexSnapshot::replaceSymbolShard(const QString& file,
                                               QList<SemanticSymbolRecord> records)
{
    const auto old = m_symbolsByFile.value(file);
    if (old) {
        for (auto it = old->byName.cbegin(); it != old->byName.cend(); ++it)
            changeMembership(m_filesByName, it.key(), file, false);
        for (auto it = old->byOwner.cbegin(); it != old->byOwner.cend(); ++it)
            changeMembership(m_filesByOwner, it.key(), file, false);
        for (auto it = old->byKind.cbegin(); it != old->byKind.cend(); ++it)
            changeMembership(m_filesByKind, it.key(), file, false);
        for (const auto& record : old->records)
            m_recordsByHandle.remove(record.localHandle);
        for (const QString& target : old->referencedFiles)
            changeMembership(m_symbolFilesByReference, target, file, false);
        m_symbolCount -= old->records.size();
    } else {
        m_fileOrder.append(file);
    }
    auto shard = std::make_shared<SymbolShard>();
    shard->records = std::move(records);
    QSet<QString> referencedSpellings;
    for (int i = 0; i < shard->records.size(); ++i) {
        const auto& record = shard->records.at(i);
        shard->byName[record.name].append(i);
        shard->byOwner[record.owner.name].append(i);
        shard->byKind[int(record.declarationKind)].append(i);
        const auto stable = symbolStableKeyText(record.stableKey);
        if (!stable.isEmpty() && !shard->byStableKey.contains(stable))
            shard->byStableKey.insert(stable, i);
        m_recordsByHandle.insert(record.localHandle, {file, i});
        if (record.owner.stableKey.isValid())
            referencedSpellings.insert(record.owner.stableKey.fileName);
        if (record.type.stableKey.isValid())
            referencedSpellings.insert(record.type.stableKey.fileName);
        m_nextHandle = qMax(m_nextHandle, record.localHandle + 1);
    }
    for (const auto& spelling : std::as_const(referencedSpellings))
        shard->referencedFiles.insert(fileKey(spelling));
    for (auto it = shard->byName.cbegin(); it != shard->byName.cend(); ++it)
        changeMembership(m_filesByName, it.key(), file, true);
    for (auto it = shard->byOwner.cbegin(); it != shard->byOwner.cend(); ++it)
        changeMembership(m_filesByOwner, it.key(), file, true);
    for (auto it = shard->byKind.cbegin(); it != shard->byKind.cend(); ++it)
        changeMembership(m_filesByKind, it.key(), file, true);
    for (const QString& target : shard->referencedFiles)
        changeMembership(m_symbolFilesByReference, target, file, true);
    m_symbolCount += shard->records.size();
    m_symbolsByFile.insert(file, std::move(shard));
}

void SemanticIndexSnapshot::replaceRelationshipShard(
    const QString& owner, QList<SemanticRelationship> records)
{
    installRelationshipRows(owner, bindRelationshipRows(std::move(records)), false);
}

std::shared_ptr<SemanticRelationshipRows> SemanticIndexSnapshot::bindRelationshipRows(
    QList<SemanticRelationship> records) const
{
    auto rows = std::make_shared<SemanticRelationshipRows>();
    SemanticRelationshipRowsBuilder builder(*rows);
    QHash<BoundEdgeKey, char> seen;
    struct Endpoint { int handle; SymbolStableKey key; };
    QHash<int, Endpoint> endpoints;
    const auto resolve = [&](int handle, const SymbolStableKey& key) -> Endpoint {
        const auto found = endpoints.constFind(handle);
        if (found != endpoints.cend()
            && (!key.isValid() || (found->key.sourcePosition == key.sourcePosition
                && found->key.sourceLength == key.sourceLength && found->key.fileName == key.fileName
                && found->key.symbolName == key.symbolName && found->key.ownerScope == key.ownerScope
                && found->key.declarationKind == key.declarationKind))) return *found;
        auto record = getSymbolRecordByStableKey(key);
        if (!record.stableKey.isValid()) {
            const auto byHandle = recordForProjectionHandle(handle);
            const auto& current = byHandle.stableKey;
            if (!key.isValid() || (current.isValid() && fileKey(key.fileName) == fileKey(current.fileName)
                && key.symbolName == current.symbolName && key.declarationKind == current.declarationKind
                && key.ownerScope == current.ownerScope))
                record = getSymbolRecordByStableKey(current);
        }
        Endpoint bound{record.localHandle, record.stableKey};
        if (bound.key.isValid()) endpoints.insert(bound.handle, bound);
        return bound;
    };
    for (auto& relationship : records) {
        const auto from = resolve(relationship.fromId, relationship.fromStableKey);
        const auto to = resolve(relationship.toId, relationship.toStableKey);
        if (!from.key.isValid() || !to.key.isValid()) continue;
        relationship.fromId = from.handle; relationship.fromStableKey = from.key;
        relationship.toId = to.handle; relationship.toStableKey = to.key;
        if (seen.tryEmplace(BoundEdgeKey{&relationship}, 0).inserted) builder.append(relationship);
    }
    return rows;
}

SemanticIndexSnapshot SemanticIndexSnapshot::withCapturedSignalRelationships(const QString& fileName,
    const QList<SemanticRelationship>& ordinary, qsizetype insertAt,
    const SemanticRelationshipRows& captured, const QList<int>& declarationHandles) const
{
    const QString owner = fileKey(fileName);
    QList<SemanticRelationship> prefix, suffix, otherOwners;
    QHash<QString,QString> evidenceOwners;
    for (qsizetype i = 0; i < ordinary.size(); ++i) {
        const auto& edge = ordinary.at(i);
        const auto& source = edge.evidenceRange.fileName;
        QString target;
        if (source.isEmpty()) target = relationshipOwner(rebindRelationship(edge));
        else {
            auto known = evidenceOwners.constFind(source);
            if (known == evidenceOwners.cend()) known = evidenceOwners.insert(source, fileKey(source));
            target = *known;
        }
        if (target != owner) otherOwners.append(edge);
        else if (i < insertAt) prefix.append(edge);
        else suffix.append(edge);
    }
    auto result = otherOwners.isEmpty() ? *this : withAdditionalRelationships(otherOwners);
    result.resetViews();

    // Bind a template once. A logical edge is still distinguished by its two
    // concrete objects and process, in the original order of first occurrence.
    auto output = std::make_shared<SemanticRelationshipRows>();
    SemanticRelationshipRowsBuilder builder(*output);
    std::deque<SemanticRelationship> boundPatterns;
    QHash<BoundEdgeKey,int> identities;
    QSet<SemanticRelationshipRows::Occurrence> seen;
    const auto appendRows = [&](const SemanticRelationshipRows& source, auto bind) {
        const auto first = boundPatterns.size();
        QList<int> identity, retained(source.patternCount(), -1);
        identity.reserve(source.patternCount());
        for (const auto& pattern : source.patterns) {
            auto& bound = boundPatterns.emplace_back(bind(pattern));
            if (bound.fromId < 0 || bound.toId < 0) identity.append(-1);
            else identity.append(identities.tryEmplace(BoundEdgeKey{&bound,false}, int(identities.size())).iterator.value());
        }
        QList<int> objects(source.objects.size(), -1), processes(source.processes.size(), -1);
        const auto concreteObject = [&](int index) {
            auto& mapped = objects[index];
            if (mapped < 0) mapped = builder.objectId(source.objects.at(index));
            return mapped;
        };
        for (const auto& captured : source.occurrences) {
            const int id = identity.at(captured.pattern);
            if (id < 0) continue;
            auto occurrence = captured;
            occurrence.pattern = id;
            if (captured.process >= 0) {
                occurrence.fromObject = concreteObject(captured.fromObject);
                occurrence.toObject = concreteObject(captured.toObject);
                auto& process = processes[captured.process];
                if (process < 0) process = builder.processId(source.processes.at(captured.process));
                occurrence.process = process;
            }
            const auto count = seen.size();
            seen.insert(occurrence);
            if (seen.size() == count) continue;
            int& mapped = retained[captured.pattern];
            if (mapped < 0) mapped = builder.patternId(boundPatterns[first + captured.pattern]);
            occurrence.pattern = mapped;
            output->occurrences.append(occurrence);
        }
    };
    const auto alreadyBound = [](const SemanticRelationship& edge) { return edge; };
    if (const auto existing = result.m_relationshipsByOwner.value(owner))
        appendRows(*existing->rows, alreadyBound);
    if (!prefix.isEmpty()) appendRows(*result.bindRelationshipRows(std::move(prefix)), alreadyBound);

    QList<SymbolStableKey> keys;
    keys.reserve(declarationHandles.size());
    QHash<int,SymbolStableKey> byHandle;
    for (const int handle : declarationHandles) {
        auto known = byHandle.constFind(handle);
        if (known == byHandle.cend()) known = byHandle.insert(handle, result.recordForProjectionHandle(handle).stableKey);
        keys.append(*known);
    }
    appendRows(captured, [&](SemanticRelationship edge) {
        const int target = edge.toId;
        int source = edge.fromId;
        if (target < 0 || target >= keys.size() || source < 0 || source >= keys.size()
            || !edge.signalDependency) return SemanticRelationship{};
        if (!keys.at(target).isValid()) return SemanticRelationship{};
        if (declarationHandles.at(source) < 0) {
            source = target;
            auto fact = std::make_shared<SemanticSignalDependency>(*edge.signalDependency);
            fact->kind = SignalDependencyKind::Coverage;
            fact->boundary = SignalStorageBoundary::Unknown;
            fact->complete = false;
            fact->limitations << QStringLiteral("The dependency source is not present in this snapshot.");
            edge.signalDependency = std::move(fact);
        }
        if (!keys.at(source).isValid()) return SemanticRelationship{};
        edge.fromId = declarationHandles.at(source);
        edge.toId = declarationHandles.at(target);
        edge.fromStableKey = keys.at(source);
        edge.toStableKey = keys.at(target);
        return edge;
    });
    if (!suffix.isEmpty()) appendRows(*result.bindRelationshipRows(std::move(suffix)), alreadyBound);
    result.installRelationshipRows(owner, std::move(output), false);
    return result;
}

bool SemanticIndexSnapshot::installRelationshipRows(const QString& owner,
    std::shared_ptr<const SemanticRelationshipRows> rows, bool validateOccurrences)
{
    auto shard = std::make_shared<RelationshipShard>();
    QVector<int> uses(rows->patternCount());
    QVector<int> identities;
    if (validateOccurrences) {
        QHash<BoundEdgeKey,int> keys;
        for (const auto& pattern : rows->patterns)
            identities.append(keys.tryEmplace(BoundEdgeKey{&pattern,false},int(keys.size())).iterator.value());
    }
    QSet<SemanticRelationshipRows::Occurrence> seen;
    for (int i = 0; i < rows->size(); ++i) {
        auto occurrence = rows->occurrences.at(i);
        ++uses[occurrence.pattern];
        if (validateOccurrences) {
            occurrence.pattern = identities.at(occurrence.pattern);
            auto size = seen.size();
            seen.insert(occurrence);
            if (size == seen.size()) return false;
        }
        const auto& pattern = rows->pattern(i);
        shard->outgoing[pattern.fromId].append(i);
        shard->incoming[pattern.toId].append(i);
    }
    QSet<QString> files;
    for (int i = 0; i < uses.size(); ++i) {
        if (uses[i] == 0) return false;
        const auto& pattern = rows->patterns[i];
        files.insert(pattern.fromStableKey.fileName);
        files.insert(pattern.toStableKey.fileName);
        if (pattern.fromId != pattern.toId) shard->multiplicities[endpointKey(pattern)] += uses[i];
    }
    for (const QString& file : files) shard->endpointFiles.insert(fileKey(file));
    if (const auto old = m_relationshipsByOwner.value(owner)) {
        for (const QString& file : old->endpointFiles)
            changeMembership(m_relationshipOwnersByEndpoint, file, owner, false);
        for (auto it = old->multiplicities.cbegin(); it != old->multiplicities.cend(); ++it) {
            const int remaining = m_edgeMultiplicity.value(it.key()) - it.value();
            if (remaining > 0) m_edgeMultiplicity.insert(it.key(), remaining);
            else { m_edgeMultiplicity.remove(it.key()); --m_relationshipEndpointCount; }
        }
        m_relationshipCount -= old->rows->size();
    }
    for (auto it = shard->multiplicities.cbegin(); it != shard->multiplicities.cend(); ++it) {
        const int count = m_edgeMultiplicity.value(it.key());
        if (count == 0) ++m_relationshipEndpointCount;
        m_edgeMultiplicity.insert(it.key(),count + it.value());
    }
    shard->rows = rows;
    for (const QString& file : shard->endpointFiles)
        changeMembership(m_relationshipOwnersByEndpoint, file, owner, true);
    m_relationshipCount += rows->size();
    if (!rows->size())
        m_relationshipsByOwner.remove(owner);
    else
        m_relationshipsByOwner.insert(owner, std::move(shard));
    return true;
}

SemanticIndexSnapshot SemanticIndexSnapshot::withAdditionalRelationships(
    const QList<SemanticRelationship>& relationships) const
{
    return withRelationshipsReplacingFiles({}, relationships);
}

SemanticIndexSnapshot SemanticIndexSnapshot::withReplacedDiagnostics(
    const QStringList& files, const QList<SemanticDiagnostic>& diagnostics) const
{
    SemanticIndexSnapshot result = *this;
    result.m_hierarchyCache = std::make_shared<HierarchyCache>();
    if (files.isEmpty())
        result.m_rawDiagnosticsByFile.clear();
    else
        for (const QString& file : files)
            if (!file.isEmpty())
                result.m_rawDiagnosticsByFile.remove(fileKey(file));
    for (const auto& diagnostic : diagnostics)
        result.m_rawDiagnosticsByFile[fileKey(diagnostic.fileName)].append(diagnostic);
    result.rebuildDiagnosticView(diagnosticDisplayLimit());
    return result;
}

SemanticIndexSnapshot SemanticIndexSnapshot::withDiagnosticDisplayLimit(int maxDiagnostics) const
{
    SemanticIndexSnapshot result = *this;
    if (diagnosticDisplayLimit() != qMax(0, maxDiagnostics)) {
        result.m_hierarchyCache = std::make_shared<HierarchyCache>();
        result.rebuildDiagnosticView(maxDiagnostics);
    }
    return result;
}

void SemanticIndexSnapshot::rebuildDiagnosticView(int maxDiagnostics)
{
    m_diagnosticView.reset();
    // Zero denotes the uncapped compatibility view used before publication.
    if (maxDiagnostics <= 0)
        return;
    const auto selection = DiagnosticPublicationPolicy::select(rawDiagnostics(), maxDiagnostics);
    auto view = std::make_shared<DiagnosticView>();
    view->limit = maxDiagnostics;
    view->producedCount = selection.producedCount;
    view->diagnostics = selection.diagnostics;
    for (const auto& diagnostic : view->diagnostics)
        view->byFile[fileKey(diagnostic.fileName)].append(diagnostic);
    m_diagnosticView = std::move(view);
}

SemanticIndexSnapshot SemanticIndexSnapshot::withReplacedSymbolShards(
    const QList<SemanticFileSymbolUpdate>& updates) const
{
    SemanticIndexSnapshot result = *this;
    result.resetViews();
    // Rebuild the derived view once, after all input and diagnostic changes.
    result.m_diagnosticView.reset();
    if (!updates.isEmpty())
        result.m_dependencies.reset();
    QSet<QString> contentFiles;
    for (const auto& update : updates) {
        if (!update.removed)
            contentFiles.insert(fileKey(update.fileName));
    }
    // Bind this write batch once, including the worker's authoritative full
    // replacement. Keep applying updates in their original order below;
    // removals and repeated keys must not be collapsed into a final-state map.
    QHash<QString, QString> contentIdentities;
    if (contentFiles.size() == 1) {
        // No parent can be shared in a one-file delta; retain its direct bind.
        const QString file = *contentFiles.cbegin();
        contentIdentities.insert(file, EditorFileIdentity::lookupKey(file));
    } else {
        contentIdentities = EditorFileIdentity::lookupKeys(contentFiles.values());
    }
    QSet<QString> referencingFiles;
    QHash<QString, SymbolStableKey> relocatedKeys;
    for (const auto& update : updates) {
        const QString file = fileKey(update.fileName);
        QHash<QString, QQueue<int>> reusable;
        for (const auto& old : getSymbolRecords(file))
            reusable[recordIdentity(old)].enqueue(old.localHandle);
        auto records = update.removed ? QList<SemanticSymbolRecord>{} : update.symbolRecords;
        for (auto& record : records) {
            const auto handles = reusable.isEmpty() ? reusable.end()
                : reusable.find(recordIdentity(record));
            record.localHandle = handles == reusable.end() || handles->isEmpty()
                ? result.m_nextHandle++ : handles->dequeue();
        }
        result.replaceSymbolShard(file, std::move(records));
        if (update.removed) {
            result.m_symbolsByFile.remove(file);
            result.m_fileOrder.removeAll(file);
            result.removeFileContent(file);
            result.m_rawDiagnosticsByFile.remove(file);
            result.replaceRelationshipShard(file, {});
        } else {
            if (!result.m_fileContents.contains(file)
                || result.m_fileContents.value(file) != update.content)
                result.m_rawDiagnosticsByFile.remove(file);
            result.replaceFileContent(file, update.content, contentIdentities.value(file));
        }
        referencingFiles |= m_symbolFilesByReference.value(file);
        for (const auto& old : getSymbolRecords(file)) {
            const auto current = result.recordForProjectionHandle(old.localHandle);
            // Keep a removed target's unresolved identity. Clearing it would
            // let legacy name fallback silently bind a different declaration.
            // A reused handle may carry the same declaration at a new position.
            relocatedKeys.insert(symbolStableKeyText(old.stableKey),
                current.stableKey.isValid() ? current.stableKey : old.stableKey);
        }
    }
    for (const QString& file : referencingFiles) {
        auto records = result.getSymbolRecords(file);
        bool changed = false;
        for (auto& record : records) {
            for (SymbolStableKey* key : {&record.owner.stableKey, &record.type.stableKey}) {
                const auto oldKey = symbolStableKeyText(*key);
                const auto moved = relocatedKeys.constFind(oldKey);
                if (moved != relocatedKeys.cend() && symbolStableKeyText(moved.value()) != oldKey) {
                    *key = moved.value();
                    changed = true;
                }
            }
        }
        if (changed)
            result.replaceSymbolShard(file, std::move(records));
    }
    return result;
}

SemanticIndexSnapshot SemanticIndexSnapshot::withRemappedSource(const SemanticFileSymbolUpdate& update,
    const QList<SemanticDiagnostic>& diagnostics, const std::function<bool(SemanticSourceRange&)>& remapRange,
    const std::function<QString(const QString&)>& remapProcess) const
{
    auto result = withReplacedSymbolShards({update});
    QHash<int, SymbolStableKey> moved;
    for (const auto& old : getSymbolRecords(update.fileName)) {
        const auto key = result.recordForProjectionHandle(old.localHandle).stableKey;
        if (old.stableKey.sourcePosition != key.sourcePosition || old.stableKey.sourceLength != key.sourceLength)
            moved.insert(old.localHandle, key);
    }
    // Trivia preserves the topology and the occurrence order. Visit each shared
    // pattern and process once, including evidence owned by a different file.
    for (auto owner = m_relationshipsByOwner.cbegin(); owner != m_relationshipsByOwner.cend(); ++owner) {
        const auto& rows = *owner.value()->rows;
        std::shared_ptr<SemanticRelationshipRows> changed;
        const auto writable = [&]() -> SemanticRelationshipRows& {
            if (!changed) changed = std::make_shared<SemanticRelationshipRows>(rows);
            return *changed;
        };
        for (size_t i = 0; i < rows.patterns.size(); ++i) {
            const auto& edge = rows.patterns[i];
            const auto from = moved.constFind(edge.fromId);
            const auto to = moved.constFind(edge.toId);
            if (from != moved.cend()) writable().patterns[i].fromStableKey = *from;
            if (to != moved.cend()) writable().patterns[i].toStableKey = *to;
            auto evidence = edge.evidenceRange;
            if (remapRange(evidence)) relocateRelationshipEvidence(writable().patterns[i], evidence);
            if (!edge.signalDependency) continue;
            const auto& detail = *edge.signalDependency;
            auto boundary = detail.boundaryEvidence;
            const bool boundaryMoved = remapRange(boundary);
            const auto process = remapProcess(detail.processId);
            auto trail = detail.sourceTrail;
            bool trailMoved = false;
            for (qsizetype j = 0; j < trail.size(); ++j) {
                auto point = trail.at(j);
                if (remapRange(point)) {
                    trail[j] = std::move(point);
                    trailMoved = true;
                }
            }
            if (boundaryMoved || trailMoved || process != detail.processId) {
                auto copy = std::make_shared<SemanticSignalDependency>(detail);
                copy->boundaryEvidence = std::move(boundary);
                copy->sourceTrail = std::move(trail);
                copy->processId = process;
                writable().patterns[i].signalDependency = std::move(copy);
            }
        }
        for (qsizetype i = 0; i < rows.processes.size(); ++i) {
            const auto& process = rows.processes.at(i);
            auto mapped = remapProcess(process);
            if (process != mapped) writable().processes[i] = std::move(mapped);
        }
        if (changed) {
            auto shard = std::make_shared<RelationshipShard>(*owner.value());
            shard->rows = std::move(changed);
            result.m_relationshipsByOwner[owner.key()] = std::move(shard);
        }
    }
    result = result.withReplacedDiagnostics({update.fileName}, diagnostics);
    result.rebuildDiagnosticView(diagnosticDisplayLimit());
    return result;
}

SemanticIndexSnapshot SemanticIndexSnapshot::withReplacedFiles(
    const QList<SemanticFileSymbolUpdate>& updates,
    const QStringList& diagnosticFiles, const QList<SemanticDiagnostic>& diagnostics,
    const QStringList& relationshipFiles, const QList<SemanticRelationship>& relationships) const
{
    auto result = withReplacedSymbolShards(updates);
    QStringList changedFiles;
    for (const auto& update : updates) changedFiles.append(update.fileName);
    const auto touchingOwners = relationshipOwnersTouchingFiles(changedFiles);
    QSet<QString> replacedOwners;
    for (const QString& file : relationshipFiles)
        replacedOwners.insert(fileKey(file));
    // Only relationship owners referencing a changed endpoint need rebinding.
    // Shared shards unrelated to the changed files keep both data and indexes.
    for (const QString& owner : touchingOwners)
        if (!replacedOwners.contains(owner))
            result.replaceRelationshipShard(owner, relationshipsOwnedByFile(owner));
    result = result.withRelationshipsReplacingFiles(relationshipFiles, relationships);
    if (!diagnosticFiles.isEmpty() || !diagnostics.isEmpty())
        result = result.withReplacedDiagnostics(diagnosticFiles, diagnostics);
    // An explicitly removed input cannot be revived by a diagnostic delta.
    for (const auto& update : updates)
        if (update.removed && !result.m_fileContents.contains(fileKey(update.fileName)))
            result.m_rawDiagnosticsByFile.remove(fileKey(update.fileName));
    result.rebuildDiagnosticView(diagnosticDisplayLimit());
    return result;
}

SemanticIndexSnapshot SemanticIndexSnapshot::withRelationshipsReplacingFiles(
    const QStringList& files, const QList<SemanticRelationship>& relationships) const
{
    SemanticIndexSnapshot result = *this;
    result.resetViews();
    QHash<QString, QList<SemanticRelationship>> grouped;
    QHash<QString,QString> evidenceOwners;
    for (const QString& file : files)
        grouped[fileKey(file)];
    for (const auto& relationship : relationships) {
        const auto& evidence = relationship.evidenceRange.fileName;
        QString owner;
        if (evidence.isEmpty()) owner = relationshipOwner(result.rebindRelationship(relationship));
        else {
            auto found = evidenceOwners.constFind(evidence);
            if (found == evidenceOwners.cend()) found = evidenceOwners.insert(evidence, fileKey(evidence));
            owner = *found;
        }
        if (!grouped.contains(owner))
            grouped.insert(owner, result.relationshipsOwnedByFile(owner));
        grouped[owner].append(relationship);
    }
    for (auto it = grouped.begin(); it != grouped.end(); ++it)
        result.replaceRelationshipShard(it.key(), std::move(it.value()));
    return result;
}

const QList<SemanticSymbolRecord>& SemanticIndexSnapshot::symbolRecordsView() const
{
    std::call_once(m_flatViews->symbolsOnce, [this] {
        m_flatViews->symbols.reserve(m_symbolCount);
        for (const QString& file : m_fileOrder)
            m_flatViews->symbols.append(m_symbolsByFile.value(file)->records);
    });
    return m_flatViews->symbols;
}

const QList<SemanticRelationship>& SemanticIndexSnapshot::relationshipsView() const
{
    std::call_once(m_flatViews->relationshipsOnce, [this] {
        m_flatViews->relationships.reserve(m_relationshipCount);
        QStringList owners = m_relationshipsByOwner.keys();
        owners.sort(Qt::CaseSensitive);
        for (const QString& owner : owners) {
            const auto& rows = *m_relationshipsByOwner.value(owner)->rows;
            for (int i = 0; i < rows.size(); ++i) m_flatViews->relationships.append(rows.at(i));
        }
    });
    return m_flatViews->relationships;
}

int SemanticIndexSnapshot::symbolRecordCount(const QString& file) const
{
    const auto shard = m_symbolsByFile.value(fileKey(file));
    return shard ? shard->records.size() : 0;
}

QList<SemanticRelationship> SemanticIndexSnapshot::relationshipsOwnedByFile(const QString& file) const
{
    return relationshipBatch(file, 0, relationshipCount(file));
}

int SemanticIndexSnapshot::relationshipCount(const QString& file) const
{
    const auto shard = m_relationshipsByOwner.value(fileKey(file));
    return shard ? int(shard->rows->size()) : 0;
}

int SemanticIndexSnapshot::relationshipPatternCount() const
{
    int result = 0;
    for (const auto& shard : m_relationshipsByOwner) result += int(shard->rows->patternCount());
    return result;
}

QList<SemanticRelationship> SemanticIndexSnapshot::relationshipBatch(const QString& file, int first, int count) const
{
    const auto shard = m_relationshipsByOwner.value(fileKey(file));
    QList<SemanticRelationship> result;
    if (!shard || first < 0 || count <= 0 || first >= shard->rows->size()) return result;
    const int end = first + qMin(count, int(shard->rows->size()) - first);
    result.reserve(end - first);
    for (int i = first; i < end; ++i) result.append(shard->rows->at(i));
    return result;
}

QStringList SemanticIndexSnapshot::relationshipOwnersTouchingFiles(const QStringList& files) const
{
    QSet<QString> owners;
    for (const QString& file : files)
        owners |= m_relationshipOwnersByEndpoint.value(fileKey(file));
    QStringList result = owners.values();
    result.sort(Qt::CaseSensitive);
    return result;
}

qsizetype SemanticIndexSnapshot::logicalBytes() const
{
    // Explicit retention accounting units, not a claim about allocator RSS.
    qsizetype bytes = qsizetype(m_symbolCount) * 2048 + qsizetype(m_relationshipCount) * 512;
    for (auto it = m_fileContents.cbegin(); it != m_fileContents.cend(); ++it)
        bytes += (it.key().size() + it.value().size()) * qsizetype(sizeof(QChar));
    for (auto it = m_contentIdentityByAlias.cbegin(); it != m_contentIdentityByAlias.cend(); ++it)
        bytes += (it.key().size() + it.value().size()) * 2 * qsizetype(sizeof(QChar)) + 256;
    for (auto it = m_rawDiagnosticsByFile.cbegin(); it != m_rawDiagnosticsByFile.cend(); ++it)
        bytes += it.value().size() * 1024;
    if (m_diagnosticView)
        bytes += m_diagnosticView->diagnostics.size() * 2048;
    return bytes;
}
