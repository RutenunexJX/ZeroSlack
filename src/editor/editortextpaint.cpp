#include "editortextpaint.h"
#include "mycodeeditor.h"

#include <QGlyphRun>
#include <QPainter>
#include <QPaintEvent>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextLayout>
#include <algorithm>

namespace {
constexpr int semanticProperty = QTextFormat::UserProperty + 3;
constexpr int semanticMarker = 1003;

bool solidForeground(const QTextCharFormat& format)
{
    return format.foreground().style() == Qt::NoBrush
        || format.foreground().style() == Qt::SolidPattern;
}

bool plainDecoration(const QTextCharFormat& format)
{
    return solidForeground(format) && format.background().style() == Qt::NoBrush
        && format.textOutline().style() == Qt::NoPen
        && format.underlineStyle() == QTextCharFormat::NoUnderline
        && !format.fontOverline() && !format.fontStrikeOut();
}

struct ColoredRun { QGlyphRun glyphs; QColor color; };
struct PaintSelection {
    int start, end;
    const QTextCharFormat* format;
    QTextBlock fullWidthBlock;
    bool plainSemantic;
};
struct Row {
    QTextBlock block;
    QPointF origin;
    QRectF bounds;
    QList<ColoredRun> runs;
    QList<QTextLayout::FormatRange> selections;
    bool native = false;
};
}

bool EditorTextPaint::paint(MyCodeEditor* editor, QPaintEvent* event,
                           const QAbstractTextDocumentLayout::PaintContext& context)
{
    if (editor->lineWrapMode() != QPlainTextEdit::NoWrap || editor->overwriteMode()
        || editor->backgroundVisible() || editor->layoutDirection() == Qt::RightToLeft
        || editor->document()->defaultTextOption().textDirection() == Qt::RightToLeft
        || context.cursorPosition < -1 || editor->textCursor().hasSelection()
        || editor->document()->defaultTextOption().flags() != QTextOption::Flags{})
        return false;

    const auto plainSemantic = [](const QTextCharFormat& format) {
        return format.intProperty(semanticProperty) == semanticMarker && plainDecoration(format);
    };
    if (std::none_of(context.selections.cbegin(), context.selections.cend(),
            [&](const auto& selection) { return plainSemantic(selection.format); }))
        return false;

    QList<PaintSelection> selections;
    selections.reserve(context.selections.size());
    for (const auto& selection : context.selections) {
        const int start = selection.cursor.selectionStart(), end = selection.cursor.selectionEnd();
        const auto fullWidthBlock = start == end && selection.format.boolProperty(QTextFormat::FullWidthSelection)
            ? selection.cursor.block() : QTextBlock{};
        selections.append({start, end, &selection.format, fullWidthBlock, plainSemantic(selection.format)});
    }

    // Keep Qt's own shaped glyphs (including fallback fonts and exact positions).
    // Pure semantic colors do not need the per-selection path clipping used by
    // QTextLayout::draw. Complex selections/typography retain Qt's full painter.
    QList<Row> rows;
    QPointF offset = editor->contentOffset();
    const QColor defaultColor = context.palette.color(QPalette::Text);
    for (auto block = editor->firstVisibleBlock(); block.isValid(); block = block.next()) {
        const QRectF bounds = editor->blockBoundingRect(block).translated(offset);
        if (bounds.top() > event->rect().bottom()) break;
        if (block.isVisible() && bounds.bottom() >= event->rect().top()) {
            auto* layout = block.layout();
            const QString text = block.text();
            if (rows.size() == 256 || text.size() > 4096 || layout->lineCount() != 1
                || !layout->preeditAreaText().isEmpty()
                || block.blockFormat().background().style() != Qt::NoBrush
                || text.contains(QChar::ObjectReplacementCharacter)) return false;

            Row row{block, offset + layout->position(), bounds, {}, {}, false};
            const int blockStart = block.position(), blockLength = block.length();
            QList<QColor> colors(text.size(), defaultColor);
            auto applyColor = [&](int start, int length, const QTextCharFormat& format) {
                const auto brush = format.foreground();
                const int first = qMax(0, start), end = qMin(start + length, int(colors.size()));
                if (brush.style() != Qt::NoBrush && first < end)
                    std::fill(colors.begin() + first, colors.begin() + end, brush.color());
            };
            for (auto fragment = block.begin(); !fragment.atEnd(); ++fragment) {
                const auto value = fragment.fragment();
                const auto format = value.charFormat();
                if (!plainDecoration(format)) { row.native = true; break; }
                applyColor(value.position() - blockStart, value.length(), format);
            }
            for (const auto& format : layout->formats()) {
                if (row.native || !plainDecoration(format.format)) { row.native = true; break; }
                applyColor(format.start, format.length, format.format);
            }

            QList<QPair<int, int>> coloredRanges;
            for (const auto& selection : std::as_const(selections)) {
                if (selection.fullWidthBlock == block) {
                    row.selections.append({0, blockLength, *selection.format});
                    row.native = true;
                    continue;
                }
                const int relativeStart = selection.start - blockStart;
                const int relativeEnd = selection.end - blockStart;
                if (selection.start == selection.end || relativeStart >= blockLength || relativeEnd <= 0)
                    continue;
                row.selections.append({relativeStart, relativeEnd - relativeStart, *selection.format});
                if (row.native) continue;
                const int start = qMax(0, relativeStart);
                const int end = qMin(int(text.size()), relativeEnd);
                if (!selection.plainSemantic) { row.native = true; continue; }
                for (const auto& range : coloredRanges)
                    if (start < range.second && end > range.first) row.native = true;
                coloredRanges.append({start, end});
                if (!row.native) applyColor(start, end - start, *selection.format);
            }
            for (int start = 0; !row.native && start < colors.size();) {
                int end = start + 1;
                while (end < colors.size() && colors[end] == colors[start]) ++end;
                const auto glyphRuns = layout->glyphRuns(start, end - start);
                for (const auto& glyphs : glyphRuns) {
                    if (glyphs.flags() & (QGlyphRun::SplitLigature | QGlyphRun::RightToLeft
                                         | QGlyphRun::Underline | QGlyphRun::Overline | QGlyphRun::StrikeOut))
                        row.native = true;
                    row.runs.append({glyphs, colors[start]});
                }
                start = end;
            }
            rows.append(std::move(row));
        }
        offset.ry() += bounds.height();
    }

    QPainter painter(editor->viewport());
    QRect clip = event->rect();
    const int rightMargin = editor->contentOffset().x()
        + qMax(qreal(editor->viewport()->width()), editor->document()->documentLayout()->documentSize().width())
        - editor->document()->documentMargin() + editor->cursorWidth();
    clip.setRight(qMin(clip.right(), rightMargin));
    painter.setClipRect(clip);
    painter.setBrushOrigin(editor->contentOffset());
    for (const auto& row : rows) {
        painter.setPen(defaultColor);
        if (row.native) {
            row.block.layout()->draw(&painter, row.origin - row.block.layout()->position(), row.selections, clip);
        } else {
            for (const auto& run : row.runs) {
                painter.setPen(run.color);
                painter.drawGlyphRun(row.origin, run.glyphs);
            }
        }
        if (context.cursorPosition >= row.block.position()
            && context.cursorPosition < row.block.position() + row.block.length()) {
            painter.setPen(defaultColor);
            row.block.layout()->drawCursor(&painter, row.origin - row.block.layout()->position(),
                context.cursorPosition - row.block.position(), editor->cursorWidth());
        }
    }
    return true;
}
