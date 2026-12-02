#ifndef ACTIVITYLOGPANELCOORDINATOR_H
#define ACTIVITYLOGPANELCOORDINATOR_H

#include <QDockWidget>
#include <QPointer>

class ActivityLogService;
class QLabel;
class QPlainTextEdit;
class QAction;

class ActivityLogPanelCoordinator : public QObject
{
public:
    explicit ActivityLogPanelCoordinator(QWidget* parent);

    QDockWidget* dock() const { return activityDock; }
    QAction* clearAction() const { return clearLogAction; }
    void setIndexFileProgress(int processed, int total);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QDockWidget* activityDock = nullptr;
    QLabel* fileProgress = nullptr;
    QPointer<QPlainTextEdit> outputText;
    QAction* clearLogAction = nullptr;
    ActivityLogService* service = nullptr;
    bool flushQueued = false;
    quint64 displayedSequence = 0;

    void schedulePendingFlush();
    void flushPendingEvents();
    bool isVisibleToUser() const;
};

#endif // ACTIVITYLOGPANELCOORDINATOR_H
