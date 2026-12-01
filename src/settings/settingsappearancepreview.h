#pragma once

#include "editorbackground.h"
#include "insightvisualstyle.h"
#include "uitypography.h"

#include <QPainter>
#include <QPainterPath>
#include <QWidget>

class SettingsAppearancePreview final : public QWidget {
public:
    explicit SettingsAppearancePreview(QWidget* parent) : QWidget(parent)
    {
        setObjectName("settingsEditorBackgroundPreview");
        setAccessibleName(tr("Editor background preview"));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFixedHeight(158);
    }

    void setOptions(const QVariantMap& values)
    {
        art.setOptions(values.value("appearance.editorBackground").toString(),
                       values.value("appearance.editorBackgroundImagePath").toString(),
                       values.value("appearance.editorBackgroundOpacity").toInt());
        codeFont = UiTypography::font();
        codeFont.setFamilies({values.value("font.family").toString(), "Cascadia Code", "Consolas", "monospace"});
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const auto& theme = InsightVisualStyle::theme();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF surface = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
        QPainterPath clip;
        clip.addRoundedRect(surface, 6, 6);
        p.setClipPath(clip);
        const QColor base = theme.surface.panel;
        p.fillRect(rect(), base);
        art.paint(p, rect(), rect(), devicePixelRatioF(), base);
        p.setFont(codeFont);
        const QFontMetricsF fm(codeFont);
        const qreal step = (height() - 26.) / 6;
        const QStringList lines = {"module uart_rx (", "  input  logic clk,", "  input  logic rx,",
                                   "  output logic valid", ");", "endmodule"};
        for (int row = 0; row < lines.size(); ++row) {
            const qreal y = 11 + step * row + fm.ascent();
            p.setPen(theme.textMuted);
            p.drawText(QPointF(12, y), QString::number(row + 1));
            qreal x = 38;
            const auto words = lines[row].split(' ', Qt::KeepEmptyParts);
            for (const auto& word : words) {
                const bool keyword = word == "module" || word == "input" || word == "logic"
                                  || word == "output" || word == "endmodule";
                const auto syntax = theme.syntax.keyword;
                const QColor keywordColor = base.lightnessF() > .5 ? syntax.darker(152) : syntax;
                p.setPen(keyword ? keywordColor : word == "uart_rx" ? theme.accent : theme.textPrimary);
                p.drawText(QPointF(x, y), word);
                x += fm.horizontalAdvance(word + ' ');
            }
        }
        p.setClipping(false);
        p.setPen(theme.border);
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(surface, 6, 6);
    }

private:
    EditorBackground art;
    QFont codeFont;
};

class SettingsTintSample final : public QWidget {
public:
    explicit SettingsTintSample(QWidget* parent) : QWidget(parent)
    {
        setFixedSize(54, 30);
        setAccessibleName(tr("Floating window tint preview"));
    }
    void setTint(int value) { tint = value; update(); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const auto& theme = InsightVisualStyle::theme();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()).adjusted(.5,.5,-.5,-.5), 4, 4);
        p.setClipPath(clip);
        QLinearGradient backdrop(0, 0, width(), height());
        backdrop.setColorAt(0, QColor("#adc4e5"));
        backdrop.setColorAt(.42, QColor("#adc4e5"));
        backdrop.setColorAt(.43, QColor("#dcbe92"));
        backdrop.setColorAt(1, theme.panelSubtle);
        p.fillRect(rect(), backdrop);
        auto surface = theme.surface.panel;
        surface.setAlphaF(tint / 100.);
        p.setBrush(surface);
        p.setPen(theme.borderStrong);
        p.drawRoundedRect(rect().adjusted(9, 4, -5, -4), 3, 3);
        p.setPen(theme.textSecondary);
        p.drawLine(15, 11, 27, 11);
        p.drawLine(15, 15, 34, 15);
    }
private:
    int tint = 90;
};
