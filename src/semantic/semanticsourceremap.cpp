#include "semanticsourceremap.h"
#include "fsmprocedure.h"

#include "semanticindexsnapshot.h"
#include "semanticdependencygraph.h"
#include "semanticpresentationremap.h"
#include "triviapositionmap.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QVector>

#include <algorithm>

namespace {
QString normalizedRemapPath(const QString& fileName)
{
    if (fileName.isEmpty())
        return QString();
    QString path = QDir::cleanPath(
        QDir::fromNativeSeparators(QFileInfo(fileName).absoluteFilePath()));
#ifdef Q_OS_WIN
    path = path.toCaseFolded();
#endif
    return path;
}

class RemapFileMatcher
{
public:
    explicit RemapFileMatcher(const QString& fileName)
        : targetFileName(fileName),
          normalizedTarget(normalizedRemapPath(fileName))
    {
    }

    bool matches(const QString& candidate) const
    {
        if (candidate.isEmpty() || normalizedTarget.isEmpty())
            return false;
        if (candidate == targetFileName)
            return true;
        const auto cached = matchCache.constFind(candidate);
        if (cached != matchCache.cend())
            return cached.value();
        const bool result = normalizedRemapPath(candidate) == normalizedTarget;
        matchCache.insert(candidate, result);
        return result;
    }

private:
    QString targetFileName;
    QString normalizedTarget;
    mutable QHash<QString, bool> matchCache;
};

class TextLineIndex
{
public:
    explicit TextLineIndex(const QString& text)
        : source(text), textLength(text.size())
    {
        lineStarts.append(0);
        for (int position = 0; position < text.size(); ++position) {
            if (text.at(position) == QLatin1Char('\n') || (text.at(position) == QLatin1Char('\r')
                && (position + 1 == text.size() || text.at(position + 1) != QLatin1Char('\n'))))
                lineStarts.append(position + 1);
            else if (text.at(position).unicode() > 127)
                nonAsciiLines.insert(lineStarts.size());
        }
        if (!nonAsciiLines.isEmpty()) {
            byteLineStarts.append(0);
            for (int i = 1; i < lineStarts.size(); ++i) {
                const int length = lineStarts.at(i) - lineStarts.at(i - 1);
                const auto bytes = nonAsciiLines.contains(i) ? QStringView(source).sliced(lineStarts.at(i - 1), length).toUtf8().size() : length;
                byteLineStarts.append(byteLineStarts.last() + bytes);
            }
        }
    }

    int positionForLineColumn(int line, int column) const
    {
        if (line <= 0 || column <= 0)
            return -1;
        const int lineIndex = line - 1;
        if (lineIndex >= lineStarts.size())
            return textLength;
        const int lineStart = lineStarts.at(lineIndex);
        const int lineEnd = lineIndex + 1 < lineStarts.size()
            ? lineStarts.at(lineIndex + 1) - 1
            : textLength;
        return qBound(lineStart, lineStart + column - 1, lineEnd);
    }

    void lineColumnForPosition(int position,
                               int* line,
                               int* column) const
    {
        const int bounded = qBound(0, position, textLength);
        const auto upper = std::upper_bound(lineStarts.cbegin(),
                                            lineStarts.cend(),
                                            bounded);
        const int lineIndex = qMax(
            0,
            static_cast<int>(std::distance(lineStarts.cbegin(), upper)) - 1);
        const int lineStart = lineStarts.at(lineIndex);
        if (line)
            *line = lineIndex + 1;
        if (column)
            *column = bounded - lineStart + 1;
    }

    int positionForByteColumn(int line, int column) const
    {
        if (!nonAsciiLines.contains(line)) return positionForLineColumn(line, column);
        const int start = lineStarts.at(line - 1);
        const int end = line < lineStarts.size() ? lineStarts.at(line) : textLength;
        const auto bytes = QStringView(source).sliced(start, end - start).toUtf8();
        const auto count = std::clamp<qsizetype>(column - 1, 0, bytes.size());
        return start + QString::fromUtf8(QByteArrayView(bytes).first(count)).size();
    }

    void lineByteColumnForPosition(int position, int* line, int* column) const
    {
        lineColumnForPosition(position, line, column);
        if (nonAsciiLines.contains(*line))
            *column = QStringView(source).sliced(lineStarts.at(*line - 1), *column - 1).toUtf8().size() + 1;
    }

    int byteOffset(int position) const {
        if (byteLineStarts.isEmpty()) return position;
        int line, column;
        lineByteColumnForPosition(position, &line, &column);
        return byteLineStarts.at(line - 1) + column - 1;
    }

private:
    const QString& source;
    QVector<int> lineStarts;
    QVector<int> byteLineStarts;
    QSet<int> nonAsciiLines;
    int textLength = 0;
};

void remapStableKey(SymbolStableKey* key,
                    const RemapFileMatcher& fileMatcher,
                    const TriviaPositionMap& positionMap)
{
    if (!key || !fileMatcher.matches(key->fileName))
        return;
    const int start = positionMap.map(key->sourcePosition, false);
    const int end = positionMap.map(key->sourcePosition + key->sourceLength,
                                    true);
    key->sourcePosition = start;
    key->sourceLength = qMax(0, end - start);
}

void remapLocation(SemanticSymbolLocation* location,
                   const RemapFileMatcher& fileMatcher,
                   const TextLineIndex& oldLineIndex,
                   const TextLineIndex& newLineIndex,
                   const TriviaPositionMap& positionMap)
{
    if (!location || !fileMatcher.matches(location->fileName))
        return;
    int oldStart = location->position;
    if (oldStart < 0) {
        oldStart = oldLineIndex.positionForLineColumn(
            location->startLine, location->startColumn);
    }
    // length covers the identifier. The displayed end can cover an entire
    // declaration, including a module body, or be the original point location.
    const int oldEnd = oldLineIndex.positionForLineColumn(location->endLine, location->endColumn);
    const int newStart = positionMap.map(oldStart, false);
    const int nameEnd = location->length > 0 ? positionMap.map(oldStart + location->length, true) : newStart;
    location->position = newStart;
    location->length = qMax(0, nameEnd - newStart);
    newLineIndex.lineColumnForPosition(newStart,
                                       &location->startLine,
                                       &location->startColumn);
    if (oldEnd >= 0)
        newLineIndex.lineColumnForPosition(oldEnd == oldStart ? newStart : positionMap.map(oldEnd, true),
                                           &location->endLine, &location->endColumn);
}

bool remapSourceRange(SemanticSourceRange* range,
                      const RemapFileMatcher& fileMatcher,
                      const TextLineIndex& oldLineIndex,
                      const TextLineIndex& newLineIndex,
                      const TriviaPositionMap& positionMap)
{
    if (!range || !fileMatcher.matches(range->fileName))
        return false;
    const bool hasOffset = range->position >= 0;
    const auto old = *range;
    const int oldStart = hasOffset ? range->position
        : oldLineIndex.positionForByteColumn(range->line, range->column);
    if (oldStart < 0) return false;
    int oldEnd = range->length > 0
        ? oldStart + range->length
        : hasOffset ? oldLineIndex.positionForLineColumn(range->endLine, range->endColumn)
                    : oldLineIndex.positionForByteColumn(range->endLine, range->endColumn);
    if (oldEnd < oldStart)
        oldEnd = oldStart;
    const int newStart = positionMap.map(oldStart, false);
    const int newEnd = oldEnd == oldStart ? newStart : positionMap.map(oldEnd, true);
    if (hasOffset) {
        range->position = newStart;
        range->length = qMax(0, newEnd - newStart);
        newLineIndex.lineColumnForPosition(newStart, &range->line, &range->column);
        newLineIndex.lineColumnForPosition(newEnd, &range->endLine, &range->endColumn);
    } else {
        // Slang relationship evidence uses one-based UTF-8 byte columns.
        newLineIndex.lineByteColumnForPosition(newStart, &range->line, &range->column);
        if (old.endLine > 0 && old.endColumn > 0)
            newLineIndex.lineByteColumnForPosition(newEnd, &range->endLine, &range->endColumn);
    }
    return old.position != range->position || old.length != range->length || old.line != range->line
        || old.column != range->column || old.endLine != range->endLine || old.endColumn != range->endColumn;
}

void remapFacts(QList<EffectiveValueFact>& facts, const RemapFileMatcher& fileMatcher,
                const TextLineIndex& lines, const TriviaPositionMap& positions, std::uint64_t revision)
{
    for (auto& fact : facts) {
        if (!fileMatcher.matches(fact.fileName)) continue;
        const bool anchoredIdentity = !fact.stableSourceIdentity.isEmpty()
            && fact.stableSourceIdentity == fact.sourceIdentityAtAnchor();
        fact.startPosition = positions.map(fact.startPosition, false);
        fact.endPosition = positions.map(fact.endPosition, true);
        if (anchoredIdentity) fact.stableSourceIdentity = fact.sourceIdentityAtAnchor();
        lines.lineColumnForPosition(fact.startPosition, &fact.line, nullptr);
        if (revision > 0) fact.documentRevision = revision;
    }
}
}

bool SemanticSourceRemapper::canRemapSnapshot(const SemanticIndexSnapshot& snapshot,
                                            const QString& fileName)
{
    // A role proof also carries cross-file process locations and input identity.
    // Let the normal semantic worker refresh it rather than publishing a mixture
    // of remapped declarations and stale connection / process evidence.
    const RemapFileMatcher fileMatcher(fileName);
    // Include expansion anchors and logical line directives need Slang's source manager.
    if (const auto* graph = snapshot.dependencyGraph()) {
        const auto includes = graph->observedIncludeFiles();
        for (auto it = includes.cbegin(); it != includes.cend(); ++it) {
            if (!it.value().isEmpty() && fileMatcher.matches(it.key())) return false;
            for (const auto& included : it.value()) if (fileMatcher.matches(included)) return false;
        }
    }
    const auto source = snapshot.getCachedFileContent(fileName);
    if (source.contains(QStringLiteral("`line")) || source.contains(QStringLiteral("`__LINE__"))) return false;
    for (const auto &record : snapshot.symbolRecordsView())
        for (const auto &info : record.presentation.objectInfoByPath)
            for (const auto &proof : info.signalRoles)
                for (auto source = proof.sourceHashes.cbegin(); source != proof.sourceHashes.cend(); ++source)
                    if (fileMatcher.matches(source.key())) return false;
    return true;
}

std::shared_ptr<const SemanticIndexSnapshot>
SemanticSourceRemapper::remapSnapshot(
    std::shared_ptr<const SemanticIndexSnapshot> snapshot,
    const QString& fileName,
    const QString& oldText,
    const QString& newText,
    const SourceTextDelta& delta,
    std::uint64_t documentRevision,
    std::uint64_t computationRevision)
{
    if (!snapshot || fileName.isEmpty())
        return snapshot;
    if (!canRemapSnapshot(*snapshot, fileName))
        return nullptr;
    const TriviaPositionMap positions(oldText, newText, delta);
    if (!positions.isCompatible()) return nullptr;
    QList<EffectiveValueFact> facts;
    return remapCompatibleSnapshot(std::move(snapshot), fileName, oldText, newText, positions,
                                   documentRevision, computationRevision, facts);
}

std::shared_ptr<const SemanticIndexSnapshot> SemanticSourceRemapper::remapCompatibleSnapshot(
    std::shared_ptr<const SemanticIndexSnapshot> snapshot, const QString& fileName,
    const QString& oldText, const QString& newText, const TriviaPositionMap& positionMap,
    std::uint64_t documentRevision, std::uint64_t computationRevision, QList<EffectiveValueFact>& facts)
{
    const RemapFileMatcher fileMatcher(fileName);
    const TextLineIndex oldLineIndex(oldText);
    const TextLineIndex newLineIndex(newText);
    remapFacts(facts, fileMatcher, newLineIndex, positionMap, documentRevision);
    const SemanticPresentationRemap presentations(normalizedRemapPath(fileName), positionMap);
    const auto remapProcedure = [&](const std::shared_ptr<const FsmProcedure::Model>& model)
        -> std::shared_ptr<const FsmProcedure::Model> {
        if (!model) return {};
        std::shared_ptr<FsmProcedure::Model> updated;
        for (qsizetype i = 0; i < model->writes.size(); ++i) {
            auto source = model->writes.at(i).source;
            if (!remapSourceRange(&source, fileMatcher, oldLineIndex, newLineIndex, positionMap)) continue;
            if (!updated) updated = std::make_shared<FsmProcedure::Model>(*model);
            updated->writes[i].source = std::move(source);
        }
        return updated ? updated : model;
    };
    QList<SemanticSymbolRecord> records = snapshot->getSymbolRecords(fileName);
    for (SemanticSymbolRecord& record : records) {
        record.fsmProcedure = remapProcedure(record.fsmProcedure);
        if (presentations.referencesMovedAnchor(record.presentation)) presentations.apply(record.presentation);
        remapStableKey(&record.stableKey, fileMatcher, positionMap);
        remapStableKey(&record.owner.stableKey, fileMatcher, positionMap);
        remapStableKey(&record.type.stableKey, fileMatcher, positionMap);
        if (!fileMatcher.matches(record.location.fileName))
            continue;
        const bool physicalAnchor = record.compilationUnitSourceOrder && record.location.position >= 0
            && record.compilationUnitSourceOffset == quint64(oldLineIndex.byteOffset(record.location.position));
        remapLocation(&record.location,
                      fileMatcher,
                      oldLineIndex,
                      newLineIndex,
                      positionMap);
        if (physicalAnchor)
            record.compilationUnitSourceOffset = newLineIndex.byteOffset(record.location.position);
        if (documentRevision > 0)
            record.presentation.documentRevision = documentRevision;
        if (computationRevision > 0)
            record.presentation.computationRevision = computationRevision;
    }

    const auto remapRange = [&](SemanticSourceRange& range) {
        return remapSourceRange(&range, fileMatcher, oldLineIndex, newLineIndex, positionMap);
    };
    QHash<QString, QString> processLocations;
    const auto remapProcess = [&](const QString& process) -> QString {
        const auto separator = process.lastIndexOf(QLatin1Char('|'));
        if (separator < 0) return process;
        const auto suffix = process.mid(separator + 1);
        auto found = processLocations.constFind(suffix);
        if (found == processLocations.cend()) {
            auto relocated = suffix;
            const auto columnAt = suffix.lastIndexOf(QLatin1Char(':'));
            const auto lineAt = columnAt > 0 ? suffix.lastIndexOf(QLatin1Char(':'), columnAt - 1) : -1;
            if (lineAt > 0) {
                SemanticSourceRange point;
                point.fileName = suffix.left(lineAt);
                point.line = QStringView(suffix).sliced(lineAt + 1, columnAt - lineAt - 1).toInt();
                point.column = QStringView(suffix).sliced(columnAt + 1).toInt();
                if (point.isValid() && remapRange(point))
                    relocated = QStringLiteral("%1:%2:%3").arg(point.fileName).arg(point.line).arg(point.column);
            }
            found = processLocations.insert(suffix, relocated);
        }
        return *found == suffix ? process : process.left(separator + 1) + *found;
    };

    QList<SemanticDiagnostic> diagnostics = snapshot->rawDiagnostics(fileName);
    for (SemanticDiagnostic& diagnostic : diagnostics) {
        if (!fileMatcher.matches(diagnostic.fileName))
            continue;
        for (SemanticSourceRange& range : diagnostic.ranges) {
            remapSourceRange(&range,
                             fileMatcher,
                             oldLineIndex,
                             newLineIndex,
                             positionMap);
        }
        if (!diagnostic.ranges.isEmpty()) {
            diagnostic.line = diagnostic.ranges.first().line;
            diagnostic.column = diagnostic.ranges.first().column;
        } else {
            const int oldPosition = oldLineIndex.positionForLineColumn(
                diagnostic.line, diagnostic.column);
            const int newPosition = positionMap.map(oldPosition, false);
            newLineIndex.lineColumnForPosition(newPosition,
                                               &diagnostic.line,
                                               &diagnostic.column);
        }
        if (documentRevision > 0)
            diagnostic.documentRevision = documentRevision;
        if (computationRevision > 0)
            diagnostic.computationRevision = computationRevision;
    }

    SemanticFileSymbolUpdate update;
    update.fileName = fileName;
    update.content = newText;
    update.symbolRecords = std::move(records);
    auto result = snapshot->withRemappedSource(update, diagnostics, remapRange, remapProcess);
    // A typedef or parameter in the edited file may supply type evidence to
    // another file. Preserve the other symbol shards unless such a key moved.
    for (const auto& owner : snapshot->symbolFiles()) {
        if (fileMatcher.matches(owner)) continue;
        auto other = result.getSymbolRecords(owner);
        bool changed = false;
        for (qsizetype i = 0; i < other.size(); ++i) {
            auto procedure = remapProcedure(other.at(i).fsmProcedure);
            if (procedure != other.at(i).fsmProcedure) {
                other[i].fsmProcedure = std::move(procedure);
                changed = true;
            }
            if (presentations.referencesMovedAnchor(other.at(i).presentation)) {
                presentations.apply(other[i].presentation);
                changed = true;
            }
        }
        if (changed) result.replaceSymbolShard(owner, std::move(other));
    }
    return std::make_shared<const SemanticIndexSnapshot>(std::move(result));
}

QList<EffectiveValueFact> SemanticSourceRemapper::remapEffectiveFacts(
    QList<EffectiveValueFact> facts,
    const QString& fileName,
    const QString& oldText,
    const QString& newText,
    const SourceTextDelta& delta,
    std::uint64_t documentRevision)
{
    const RemapFileMatcher fileMatcher(fileName);
    const TextLineIndex newLineIndex(newText);
    const TriviaPositionMap positionMap(oldText, newText, delta);
    remapFacts(facts, fileMatcher, newLineIndex, positionMap, documentRevision);
    return facts;
}
