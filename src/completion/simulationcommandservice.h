#pragma once
#include "simulationcommandplanner.h"
#include "zeroslackexport.h"
#include <QObject>
#include <QPointer>
#include <optional>

class TabManager;
class WorkspaceManager;
class MyCodeEditor;
class QWidget;

class ZEROSLACK_API SimulationCommandService final : public QObject
{
    Q_OBJECT
  public:
    SimulationCommandService(TabManager *tabs, WorkspaceManager *workspaces, QWidget *parent);
    void manage();
    SimulationCommandRequest currentRequest() const;
    static QString materializeSupport(const QString &workspace, const QString &kind, QStringList *files);

  private:
    QPointer<TabManager> tabs;
    QPointer<WorkspaceManager> workspaces;
    QPointer<QWidget> owner;
};
