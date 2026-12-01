#include "saferenameservice.h"

#include "definitionservice.h"
#include "editorfileidentity.h"
#include "semanticindexsnapshot.h"
#include "svtokenutils.h"

#include <QStringList>
#include <QStringView>

#include <algorithm>
#include <utility>

namespace {

struct RenameDocument {
    QString fileName;
    QString text;
};

struct LineInfo {
    int line = 1;
    int column = 0;
    qsizetype start = 0;
    qsizetype end = -1;
    QStringView lineText;

    void advanceTo(const QString& text, int position)
    {
        const auto bounded = std::clamp<qsizetype>(position, 0, text.size());
        while (end < bounded) {
            if (end >= 0) {
                start = end + 1;
                ++line;
            }
            end = text.indexOf(QLatin1Char('\n'), start);
            if (end < 0)
                end = text.size();
        }
        column = int(bounded - start);
        lineText = QStringView(text).sliced(start, end - start);
    }
};

bool isIdentifierCodePosition(const LineInfo& info)
{
    if (info.column < 0 || info.column >= info.lineText.size())
        return false;

    bool inString = false;
    bool escaped = false;
    for (int i = 0; i < info.column; ++i) {
        const QChar ch = info.lineText.at(i);
        if (inString) {
            if (escaped)
                escaped = false;
            else if (ch == QLatin1Char('\\'))
                escaped = true;
            else if (ch == QLatin1Char('"'))
                inString = false;
            continue;
        }

        if (ch == QLatin1Char('"')) {
            inString = true;
            continue;
        }
        if (ch == QLatin1Char('/')
            && i + 1 < info.lineText.size()
            && info.lineText.at(i + 1) == QLatin1Char('/')) {
            return false;
        }
    }
    return !inString;
}

QHash<QString, RenameDocument> availableFileContents(
    SemanticIndex* index,
    const SafeRenamePlanQuery& query)
{
    const auto snapshot = index ? index->snapshot() : nullptr;
    const QStringList symbolFiles = snapshot ? snapshot->symbolFiles() : QStringList{};
    QStringList paths = symbolFiles + query.openFileContents.keys();
    paths.append(query.fileName);
    if (snapshot)
        paths.append(snapshot->fileContentsView().keys());
    paths.removeDuplicates();
    const auto identities = EditorFileIdentity::lookupKeys(paths);
    QHash<QString, RenameDocument> contents;
    const auto insertContent = [&](const QString& fileName, const QString& text) {
        const QString key = identities.value(fileName);
        if (!key.isEmpty())
            contents.insert(key, {EditorFileIdentity::normalized(fileName), text});
    };

    if (snapshot) {
        const auto& saved = snapshot->fileContentsView();
        for (auto it = saved.cbegin(); it != saved.cend(); ++it)
            insertContent(it.key(), it.value());
        for (const QString& fileName : symbolFiles) {
            if (contents.contains(identities.value(fileName)))
                continue;
            const QString content = snapshot->getCachedFileContent(fileName);
            if (!content.isEmpty())
                insertContent(fileName, content);
        }
    }

    for (auto it = query.openFileContents.constBegin();
         it != query.openFileContents.constEnd();
         ++it) {
        insertContent(it.key(), it.value());
    }
    if (!query.fileName.isEmpty() || !query.documentText.isEmpty())
        insertContent(query.fileName, query.documentText);
    return contents;
}

DefinitionQuery definitionQueryForOccurrence(
    SemanticIndex* index,
    const QString& fileName,
    const LineInfo& info,
    const QString& symbolName,
    int position,
    const QString& moduleName)
{
    DefinitionQuery query;
    query.symbolName = symbolName;
    query.fileName = fileName;
    query.cursorLine = info.line;
    query.cursorColumn = info.column;
    query.linePrefixBeforeCursor =
        info.lineText.first(info.column).toString();

    if (!moduleName.isEmpty())
        query.moduleName = moduleName;
    else if (index)
        query.moduleName = index->currentModuleAt(fileName, position);
    return query;
}

bool sameStableKey(const SymbolStableKey& lhs, const SymbolStableKey& rhs)
{
    return lhs.isValid() && rhs.isValid() && lhs == rhs;
}

bool definitionMatchesSubject(const DefinitionResult& result,
                              const SymbolStableKey& subjectStableKey)
{
    if (!result.found)
        return false;
    if (sameStableKey(result.symbolStableKey, subjectStableKey))
        return true;
    return sameStableKey(result.symbolRecord.stableKey, subjectStableKey);
}

int lineStartPosition(const QString& text, int oneBasedLine)
{
    if (oneBasedLine <= 1)
        return 0;
    int line = 1;
    for (int i = 0; i < text.size(); ++i) {
        if (text.at(i) == QLatin1Char('\n')) {
            ++line;
            if (line == oneBasedLine)
                return i + 1;
        }
    }
    return -1;
}

int recordNamePositionInContent(const SemanticSymbolRecord& record,
                                const QString& content)
{
    if (record.name.isEmpty() || content.isEmpty())
        return -1;

    if (record.location.position >= 0
        && record.location.position + record.name.size() <= content.size()
        && SvTokenUtils::isWordAt(
            content, record.name, record.location.position, true)) {
        return record.location.position;
    }

    const int start = lineStartPosition(content, record.location.startLine);
    if (start < 0)
        return -1;
    int end = content.indexOf(QLatin1Char('\n'), start);
    if (end < 0)
        end = content.size();
    const QString line = content.mid(start, end - start);

    const int preferred = qMax(0, record.location.startColumn - 1);
    int pos = SvTokenUtils::indexOfWord(line, record.name, preferred, true);
    if (pos >= 0)
        return start + pos;
    pos = SvTokenUtils::indexOfWord(line, record.name, 0, true);
    return pos >= 0 ? start + pos : -1;
}

QList<SemanticSymbolRecord> conflictingDefinitionsForName(
    SemanticIndex* index,
    const QString& newName,
    const SymbolStableKey& subjectStableKey,
    const SafeRenamePlanQuery& query)
{
    QList<SemanticSymbolRecord> conflicts;
    if (!index || newName.isEmpty())
        return conflicts;

    SemanticQueryContext context;
    context.fileName = query.fileName;
    context.moduleName = query.moduleName;
    const QList<SemanticSymbolRecord> candidates =
        index->findDefinitionRecords(newName, context);
    for (const SemanticSymbolRecord& candidate : candidates) {
        if (sameStableKey(candidate.stableKey, subjectStableKey))
            continue;
        conflicts.append(candidate);
    }
    return conflicts;
}

QString statusMessage(SafeRenamePlanStatus status)
{
    switch (status) {
    case SafeRenamePlanStatus::Ready:
        return QStringLiteral("Rename plan ready.");
    case SafeRenamePlanStatus::InvalidSymbol:
        return QStringLiteral("Select a valid SystemVerilog identifier.");
    case SafeRenamePlanStatus::InvalidNewName:
        return QStringLiteral("Enter a valid SystemVerilog identifier.");
    case SafeRenamePlanStatus::NoChange:
        return QStringLiteral("The new name is unchanged.");
    case SafeRenamePlanStatus::DefinitionNotFound:
        return QStringLiteral("No definition was found for the selected symbol.");
    case SafeRenamePlanStatus::ConflictingDefinition:
        return QStringLiteral("The new name conflicts with an existing definition.");
    case SafeRenamePlanStatus::MissingFileContent:
        return QStringLiteral("One or more referenced files are not available for rename.");
    case SafeRenamePlanStatus::AmbiguousEditRange:
        return QStringLiteral("A rename location could not be mapped safely.");
    }
    return QStringLiteral("Rename unavailable.");
}

} // namespace

int SafeRenamePlan::editCount() const
{
    int count = 0;
    for (const SafeRenameFileEdits& edits : fileEdits)
        count += edits.edits.size();
    return count;
}

SafeRenameService::SafeRenameService(SemanticIndex* semanticIndex)
    : index(semanticIndex ? semanticIndex : SemanticIndex::getInstance())
{
}

void SafeRenameService::setSemanticIndex(SemanticIndex* semanticIndex)
{
    index = semanticIndex ? semanticIndex : SemanticIndex::getInstance();
}

SafeRenamePlan SafeRenameService::createRenamePlan(
    const SafeRenamePlanQuery& query) const
{
    SafeRenamePlan plan;
    plan.symbolName = query.symbolName.trimmed();
    plan.newName = query.newName.trimmed();

    if (!isValidIdentifier(plan.symbolName)) {
        plan.status = SafeRenamePlanStatus::InvalidSymbol;
        plan.message = statusMessage(plan.status);
        return plan;
    }
    if (!isValidIdentifier(plan.newName)) {
        plan.status = SafeRenamePlanStatus::InvalidNewName;
        plan.message = statusMessage(plan.status);
        return plan;
    }
    if (plan.symbolName == plan.newName) {
        plan.status = SafeRenamePlanStatus::NoChange;
        plan.message = statusMessage(plan.status);
        return plan;
    }

    SemanticIndex* idx = semanticIndex();
    DefinitionService definitionService(idx);
    LineInfo subjectLine;
    subjectLine.advanceTo(query.documentText, query.cursorPosition);
    DefinitionQuery subjectQuery =
        definitionQueryForOccurrence(idx,
                                     query.fileName,
                                     subjectLine,
                                     plan.symbolName,
                                     qMax(0, query.cursorPosition),
                                     query.moduleName);
    const DefinitionResult subject = definitionService.resolveDefinition(subjectQuery);
    if (!subject.found || !subject.symbolStableKey.isValid()) {
        plan.status = SafeRenamePlanStatus::DefinitionNotFound;
        plan.message = statusMessage(plan.status);
        return plan;
    }

    plan.subjectRecord = subject.symbolRecord;
    plan.subjectStableKey = subject.symbolStableKey;

    plan.conflictingDefinitions =
        conflictingDefinitionsForName(idx, plan.newName, plan.subjectStableKey, query);
    if (!query.forceConflicts && !plan.conflictingDefinitions.isEmpty()) {
        plan.status = SafeRenamePlanStatus::ConflictingDefinition;
        plan.message = statusMessage(plan.status);
        return plan;
    }

    const auto contents = availableFileContents(idx, query);
    const QString subjectFile = EditorFileIdentity::lookupKey(plan.subjectRecord.location.fileName);
    const QString subjectContent = contents.value(subjectFile).text;
    if (!plan.subjectRecord.location.fileName.isEmpty()
        && subjectContent.isEmpty()) {
        plan.status = SafeRenamePlanStatus::MissingFileContent;
        plan.message = statusMessage(plan.status);
        return plan;
    }

    const int subjectPosition = recordNamePositionInContent(plan.subjectRecord, subjectContent);
    if (subjectPosition < 0) {
        plan.status = SafeRenamePlanStatus::AmbiguousEditRange;
        plan.message = statusMessage(plan.status);
        return plan;
    }

    const QString activeFile = EditorFileIdentity::lookupKey(query.fileName);
    for (auto it = contents.constBegin(); it != contents.constEnd(); ++it) {
        const QString& fileName = it->fileName;
        const QString& content = it->text;
        const QString moduleName = it.key() == activeFile ? query.moduleName : QString();
        const int declaration = it.key() == subjectFile ? subjectPosition : -1;
        SafeRenameFileEdits fileEdits{fileName, {}};
        const auto makeEdit = [&](int position) {
            return SafeRenameTextEdit{fileName, position, int(plan.symbolName.size()),
                                      plan.symbolName, plan.newName};
        };
        LineInfo line;
        for (int position = SvTokenUtils::indexOfWord(content, plan.symbolName, 0, true);
             position >= 0;
             position = SvTokenUtils::indexOfWord(content, plan.symbolName, position + plan.symbolName.size(), true)) {
            // The declaration was independently verified against the selected record.
            if (position == declaration) {
                fileEdits.edits.append(makeEdit(position));
                continue;
            }
            line.advanceTo(content, position);
            if (!isIdentifierCodePosition(line))
                continue;
            const DefinitionQuery occurrenceQuery =
                definitionQueryForOccurrence(idx,
                                             fileName,
                                             line,
                                             plan.symbolName,
                                             position,
                                             moduleName);
            const DefinitionResult result =
                definitionService.resolveDefinition(occurrenceQuery);
            if (!definitionMatchesSubject(result, plan.subjectStableKey))
                continue;
            fileEdits.edits.append(makeEdit(position));
        }
        if (!fileEdits.edits.isEmpty())
            plan.fileEdits.append(std::move(fileEdits));
    }
    if (plan.editCount() <= 0) {
        plan.status = SafeRenamePlanStatus::AmbiguousEditRange;
        plan.message = statusMessage(plan.status);
        return plan;
    }

    plan.status = SafeRenamePlanStatus::Ready;
    plan.message = statusMessage(plan.status);
    return plan;
}

bool SafeRenameService::isValidIdentifier(const QString& text)
{
    return SvTokenUtils::isIdentifier(text, true);
}

SemanticIndex* SafeRenameService::semanticIndex() const
{
    return index ? index : SemanticIndex::getInstance();
}
