#include "previewsource.h"
#include "documentmodel.h"
#include "semanticindexsnapshot.h"

namespace {
qsizetype lineStartAt(const QString& text, int line, qsizetype start = 0) {
    if (line < 1) return -1;
    for (int row = 1; row < line; ++row) {
        const auto newline = text.indexOf('\n', start);
        if (newline < 0) return -1;
        start = newline + 1;
    }
    return start;
}
qsizetype lineEndAt(const QString& text, qsizetype start) {
    const auto newline = text.indexOf('\n', start);
    return newline < 0 ? text.size() : newline;
}
qsizetype offsetInLine(const QString& text, qsizetype start, qsizetype column) {
    if (start < 0 || column < 1) return -1;
    const auto end = lineEndAt(text, start);
    return column - 1 <= end - start ? start + column - 1 : -1;
}
}

PreviewSource PreviewSource::capture(const QString& fileName, DocumentModel* documents,
    const std::shared_ptr<const SemanticIndexSnapshot>& locationSnapshot)
{
    PreviewSource source;
    if (locationSnapshot) {
        const auto cached = locationSnapshot->cachedFileSource(fileName);
        source.hasLocationWitness = cached.exists;
        source.locationText = cached.text;
        source.documentId = cached.fileKey;
    }
    if (documents) {
        const auto document = documents->documentForFile(fileName);
        if (!document.documentId.isEmpty()) {
            source.exists = true;
            source.origin = QStringLiteral("open document");
            source.documentId = document.documentId;
            source.documentRevision = document.textVersion;
            source.text = document.text;
            return source;
        }
    }
    source.exists = source.hasLocationWitness;
    source.origin = source.exists ? QStringLiteral("semantic snapshot") : QStringLiteral("unavailable");
    source.text = source.locationText;
    return source;
}

PreviewExcerpt PreviewSource::excerpt(int line, int column, int endLine, int endColumn,
                                     int before, int after) const
{
    PreviewExcerpt result;
    if (!exists) {
        result.reason = QStringLiteral("Preview source unavailable.");
        return result;
    }
    if (!hasLocationWitness) {
        result.stale = true;
        result.reason = QStringLiteral("Location source version unavailable. Refresh analysis before previewing.");
        return result;
    }
    if (text.isEmpty()) {
        result.stale = text != locationText;
        result.reason = QStringLiteral("The current document is empty; no code preview is available.");
        return result;
    }
    const auto anchor = lineStartAt(text, line);
    if (anchor < 0) {
        result.stale = text != locationText;
        result.reason = QStringLiteral("Preview location is no longer available. Refresh analysis.");
        return result;
    }
    const bool sameSource = text == locationText;
    const auto witness = sameSource ? anchor : lineStartAt(locationText, line);
    auto endOffset = [&](const QString& source, qsizetype start) -> qsizetype {
        if (start < 0 || endLine < line) return -1;
        return offsetInLine(source, lineStartAt(source, endLine - line + 1, start), endColumn);
    };
    if (offsetInLine(locationText, witness, qMax(1, column)) < 0
        || (endLine > 0 && endColumn > 0
            && (endLine < line || (endLine == line && endColumn <= column)
                || endOffset(locationText, witness) < 0))) {
        result.stale = true;
        result.reason = QStringLiteral("Preview range does not match its analysis source. Refresh analysis.");
        return result;
    }
    if (!sameSource) {
        // Permit edits after the witnessed anchor (e.g. an unsaved same-line
        // note). Any changed prefix or anchor invalidates its old coordinates.
        if (endLine < line || (endLine == line && endColumn <= column)) {
            endLine = line;
            endColumn = int(lineEndAt(locationText, witness) - witness) + 1;
        }
        const auto end = endOffset(locationText, witness);
        const auto currentEnd = endOffset(text, anchor);
        if (end < 0 || end != currentEnd
            || QStringView(text).first(end) != QStringView(locationText).first(end)) {
            result.stale = true;
            result.reason = QStringLiteral("Source changed before this location. Refresh analysis before previewing.");
            return result;
        }
    }
    result.firstLine = qMax(1, line - qMax(0, before));
    auto start = anchor;
    for (int row = line; row > result.firstLine; --row)
        start = start < 2 ? 0 : text.lastIndexOf('\n', start - 2) + 1;
    const qint64 last = qint64(line) + qMax(0, after);
    for (qint64 row = result.firstLine; row <= last && start < text.size(); ++row) {
        const auto end = lineEndAt(text, start);
        result.lines.append(text.mid(start, end - start));
        start = end + 1;
    }
    result.available = !result.lines.isEmpty();
    return result;
}
