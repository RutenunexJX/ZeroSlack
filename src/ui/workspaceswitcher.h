#pragma once

#include "zeroslackexport.h"
#include <QObject>
#include <QList>
#include <QPoint>
#include <QPointer>
#include <QString>
#include <functional>
#include <memory>

class QTabBar;
class QMenu;
class QMouseEvent;
class QWidget;
class WorkspaceManager;
class WorkspaceSessionCoordinator;
class TabManager;

class ZEROSLACK_API WorkspaceSwitcher final : public QObject {
public:
    WorkspaceSwitcher(WorkspaceManager* workspaces, TabManager* tabs,
                      WorkspaceSessionCoordinator* sessions,
                      std::function<void()> openWorkspace, QWidget* parent);
    QWidget* createStrip(QWidget* parent);
private:
    bool eventFilter(QObject* object, QEvent* event) override;
    bool handleWorkspaceMouse(QTabBar* bar, QMouseEvent* mouse);
    void refresh();
    void showContextMenu(QTabBar* bar, const QPoint& point);
    void requestWorkspace(const QString& path, bool close, QMenu* menu = nullptr, QTabBar* arrowBar = nullptr);
    QPointer<WorkspaceManager> workspaces;
    QPointer<TabManager> tabs;
    QPointer<WorkspaceSessionCoordinator> sessions;
    std::function<void()> openWorkspace;
    QList<QPointer<QTabBar>> bars;
    struct {
        QPointer<QTabBar> bar;
        QString path;
        QPoint origin;
    } press;
    struct ArrowNavigation {
        QPointer<QTabBar> bar;
        QString path;
    };
    QPointer<QTabBar> arrowSource;
    std::weak_ptr<ArrowNavigation> queuedArrows;
};
