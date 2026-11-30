#include "symbolanalyzerworkspace.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QTextStream>
#include <utility>

namespace {
constexpr qint64 kWorkspaceCachedContentLimitBytes = 512 * 1024;

QString normalizedWorkspaceSymbolFileName(const QString& fileName)
{
    if (fileName.isEmpty())
        return QString();
    QString result = QDir::cleanPath(
        QDir::fromNativeSeparators(QFileInfo(fileName).absoluteFilePath()));
#ifdef Q_OS_WIN
    result = result.toCaseFolded();
#endif
    return result;
}

template<typename Row, typename FileOf>
QHash<QString, QList<Row>> groupByFile(QList<Row> rows, FileOf fileOf)
{
    QHash<QString, QList<Row>> byFile;
    QHash<QString, QString> keys;
    for (auto& row : rows) {
        const auto& file = fileOf(row);
        if (file.isEmpty()) continue;
        auto key = keys.constFind(file);
        if (key == keys.cend()) key = keys.insert(file, normalizedWorkspaceSymbolFileName(file));
        byFile[*key].append(std::move(row));
    }
    return byFile;
}

QString readTextFileIfSmall(const QString& filePath)
{
    const QFileInfo fileInfo(filePath);
    if (fileInfo.size() > kWorkspaceCachedContentLimitBytes)
        return QString();

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly | QFile::Text))
        return QString();
    QTextStream stream(&file);
    return stream.readAll();
}

} // namespace

WorkspaceAnalysisResult SymbolAnalyzerWorkspace::buildWorkspaceAnalysisResult(
    const QStringList& svFiles,
    QList<SemanticSymbolRecord> allRecords,
    QList<EffectiveValueFact> effectiveValueFacts,
    std::function<bool()> isCancelled,
    const QHash<QString, QString>& analyzedFileContents)
{
    WorkspaceAnalysisResult result;
    QHash<QString, QList<SemanticSymbolRecord>> byFile =
        groupByFile(std::move(allRecords), [](const auto& row) -> const QString& { return row.location.fileName; });
    const QHash<QString, QList<EffectiveValueFact>> factsByFile =
        groupByFile(std::move(effectiveValueFacts), [](const auto& row) -> const QString& { return row.fileName; });
    QHash<QString, QString> contentsByFile;
    for (auto it = analyzedFileContents.constBegin();
         it != analyzedFileContents.constEnd();
         ++it) {
        contentsByFile.insert(
            normalizedWorkspaceSymbolFileName(it.key()), it.value());
    }
    result.files.reserve(svFiles.size());

    for (const QString& filePath : svFiles) {
        if (isCancelled && isCancelled()) {
            result.cancelled = true;
            break;
        }
        WorkspaceFileAnalysis fileResult;
        fileResult.fileName = filePath;
        const QString normalized =
            normalizedWorkspaceSymbolFileName(filePath);
        fileResult.content = contentsByFile.contains(normalized)
            ? contentsByFile.value(normalized)
            : readTextFileIfSmall(filePath);
        fileResult.symbolRecords =
            byFile.value(normalized);
        fileResult.effectiveValueFacts =
            factsByFile.value(normalized);
        result.totalSymbols += fileResult.symbolRecords.size();
        result.files.append(std::move(fileResult));
    }

    return result;
}
