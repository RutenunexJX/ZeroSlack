#include "uicontrols.h"
#include "uitypography.h"
#include "activitylogpanelcoordinator.h"

#include "activitylogservice.h"
#include "roundedicons.h"

#include <QHBoxLayout>
#include <QEvent>
#include <QLabel>
#include <QPlainTextEdit>
#include <QAction>
#include <QScrollBar>
#include <QTextCursor>
#include <QTextBlockFormat>
#include <QVBoxLayout>

ActivityLogPanelCoordinator::ActivityLogPanelCoordinator(QWidget* parent)
    : QObject(nullptr), service(ActivityLogService::getInstance())
{
    auto* panel = new QWidget(parent);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8, 3, 8, 3);
    layout->setSpacing(0);

    fileProgress = UiControls::label(panel);
    fileProgress->setObjectName(QStringLiteral("semanticIndexFileCount"));
    UiTypography::apply(fileProgress, UiTypography::Role::Body);
    fileProgress->hide();
    layout->addWidget(fileProgress);

    outputText = UiControls::readOnlyText(panel);
    outputText->setObjectName(QStringLiteral("activityOutputText"));
    outputText->setReadOnly(true);
    UiTypography::apply(outputText, UiTypography::Role::Body);
    outputText->document()->setMaximumBlockCount(2000);
    outputText->installEventFilter(this);
    outputText->setLineWrapMode(QPlainTextEdit::NoWrap);
    layout->addWidget(outputText);

    activityDock = new QDockWidget(QObject::tr("Activity"), parent);
    activityDock->setObjectName(QStringLiteral("activityDock"));
    activityDock->setWidget(panel);
    activityDock->setFeatures(QDockWidget::DockWidgetMovable |
                              QDockWidget::DockWidgetFloatable |
                              QDockWidget::DockWidgetClosable);
    clearLogAction = new QAction(RoundedIcons::icon(RoundedIcons::Clear), QObject::tr("Clear Activity"), activityDock);
    clearLogAction->setObjectName(QStringLiteral("activityLogClearAction"));
    clearLogAction->setToolTip(QObject::tr("Clear Activity"));

    connect(service, &ActivityLogService::eventAppended, this, [this] {
        if (!flushQueued && outputText && outputText->isVisible())
            schedulePendingFlush();
    });
    connect(service, &ActivityLogService::cleared, this, [this] {
        displayedSequence = 0;
        if (outputText && !outputText->document()->isEmpty())
            outputText->clear();
        if (isVisibleToUser())
            schedulePendingFlush();
    });
    connect(activityDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible)
            schedulePendingFlush();
    });
    QObject::connect(clearLogAction,
                     &QAction::triggered,
                     service,
                     &ActivityLogService::clear);
}

void ActivityLogPanelCoordinator::setIndexFileProgress(int processed, int total)
{
    if (total <= 0) {
        fileProgress->hide();
        return;
    }
    fileProgress->setText(tr("已处理 %1/%2 个文件").arg(processed).arg(total));
    fileProgress->show();
}

bool ActivityLogPanelCoordinator::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == outputText && event->type() == QEvent::Show)
        schedulePendingFlush();
    return QObject::eventFilter(watched, event);
}

void ActivityLogPanelCoordinator::schedulePendingFlush()
{
    if (flushQueued)
        return;
    flushQueued = true;
    QMetaObject::invokeMethod(
        this,
        [this]() {
            flushQueued = false;
            flushPendingEvents();
        },
        Qt::QueuedConnection);
}

void ActivityLogPanelCoordinator::flushPendingEvents()
{
    if (!isVisibleToUser())
        return;

    const auto events = service->eventsAfter(displayedSequence);
    if (events.isEmpty())
        return;
    QStringList lines;
    lines.reserve(events.size());
    for (const auto& event : events)
        lines.append(ActivityLogService::formatEvent(event));
    QScrollBar* scrollBar = outputText->verticalScrollBar();
    const bool followTail = !outputText->textCursor().hasSelection()
        && scrollBar->value() >= scrollBar->maximum();
    QTextCursor cursor(outputText->document());
    cursor.movePosition(QTextCursor::End);
    cursor.beginEditBlock();
    QTextBlockFormat format;
    format.setBottomMargin(4);
    cursor.mergeBlockFormat(format);
    if (!outputText->document()->isEmpty())
        cursor.insertBlock();
    cursor.insertText(lines.join(QLatin1Char('\n')));
    cursor.endEditBlock();
    if (followTail)
        scrollBar->setValue(scrollBar->maximum());
    displayedSequence = events.constLast().sequence;
    service->markReadThrough(displayedSequence);
}

bool ActivityLogPanelCoordinator::isVisibleToUser() const
{
    return outputText
        && outputText->isVisible()
        && !outputText->visibleRegion().isEmpty();
}
