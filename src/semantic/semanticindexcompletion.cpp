#include "semanticindex.h"

#include "semanticindexsnapshot.h"
#include "symboltaxonomy.h"

#include <QFile>
#include <QTextBlock>
#include <QTextDocument>

namespace {
int sourceLineAt(const QString& text, int cursorPosition)
{
    // Editor positions are UTF-16 offsets. Qt normalizes paragraph and frame
    // markers on insertion, so retain its offset mapping for those sources.
    if (text.contains(QChar::ParagraphSeparator) || text.contains(QChar::LineSeparator) || text.contains(QChar(0xfdd0))
        || text.contains(QChar(0xfdd1))) {
        const QTextDocument document(text);
        return document.findBlock(qMin(cursorPosition, document.characterCount() - 1)).blockNumber() + 1;
    }
    const auto firstCarriage = text.indexOf(QLatin1Char('\r'));
    const auto prefix = QStringView(text).left(qMin<qsizetype>(cursorPosition, text.size()));
    if (firstCarriage < 0 || firstCarriage >= prefix.size())
        return 1 + prefix.count(QLatin1Char('\n'));

    int line = 1 + prefix.first(firstCarriage).count(QLatin1Char('\n'));
    qsizetype offset = firstCarriage;
    for (qsizetype position = firstCarriage; position < cursorPosition && offset < text.size(); ++position) {
        const QChar ch = text.at(offset++);
        if (ch == QLatin1Char('\r')) {
            if (offset < text.size() && text.at(offset) == QLatin1Char('\n'))
                ++offset;
            ++line;
        } else if (ch == QLatin1Char('\n')) {
            ++line;
        }
    }
    return line;
}
}

QString SemanticIndex::currentModuleAt(const QString& fileName, int cursorPosition) const
{
    if (!m_snapshot || fileName.isEmpty() || cursorPosition < 0)
        return QString();

    QList<SemanticSymbolRecord> modules;
    const auto fileRecords = m_snapshot->getSymbolRecords(fileName);
    for (const SemanticSymbolRecord& record : fileRecords) {
        if (record.declarationKind == SymbolTaxonomy::DeclarationKind::Module)
            modules.append(record);
    }

    if (modules.isEmpty())
        return QString();

    QString content = getCachedFileContent(fileName);
    if (content.isEmpty()) {
        QFile file(fileName);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text))
            content = QString::fromUtf8(file.readAll());
    }
    if (content.isEmpty())
        return QString();

    const int cursorLine = sourceLineAt(content, cursorPosition);

    const SemanticSymbolRecord* containingModule = nullptr;
    for (const SemanticSymbolRecord& module : modules) {
        if (!isValidModuleName(module.name)
            || module.location.startLine <= 0
            || module.location.endLine < module.location.startLine
            || cursorLine < module.location.startLine
            || cursorLine > module.location.endLine) {
            continue;
        }
        if (!containingModule
            || module.location.startLine
                > containingModule->location.startLine) {
            containingModule = &module;
        }
    }
    return containingModule ? containingModule->name : QString();
}
