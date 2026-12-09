#include "workspaceswitcher.h"
#include "workspacemanager.h"
#include "workspacesessioncoordinator.h"
#include "tabmanager.h"
#include "editorfileidentity.h"
#include "roundedicons.h"
#include "uicontrols.h"
#include <QApplication>
#include <QDir>
#include <QDrag>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>

namespace {
void dragWorkspaceReference(QTabBar* bar, const QString& path)
{
    const QJsonObject project{{"version", 1}, {"application", "zeroslack"}, {"target", path}};
    auto* mime = new QMimeData;
    mime->setData("application/x-appsuite-map-project", QJsonDocument(project).toJson(QJsonDocument::Compact));
    auto* drag = new QDrag(bar);
    drag->setMimeData(mime);
    const QSize size = bar->iconSize();
    drag->setPixmap(RoundedIcons::icon(RoundedIcons::Workspaces).pixmap(size, bar->devicePixelRatioF()));
    drag->setHotSpot(QRect(QPoint(), size).center());
    drag->exec(Qt::LinkAction, Qt::LinkAction);
}
}

WorkspaceSwitcher::WorkspaceSwitcher(WorkspaceManager* workspaces, TabManager* tabs,
                                     WorkspaceSessionCoordinator* sessions,
                                     std::function<void()> openWorkspace, QWidget* parent)
    : QObject(parent), workspaces(workspaces), tabs(tabs), sessions(sessions),
      openWorkspace(std::move(openWorkspace))
{
    connect(workspaces, &WorkspaceManager::workspaceListChanged, this, &WorkspaceSwitcher::refresh);
    connect(workspaces, &WorkspaceManager::workspaceActivated, this, &WorkspaceSwitcher::refresh);
    connect(workspaces, &WorkspaceManager::workspaceClosed, this, &WorkspaceSwitcher::refresh);
    connect(tabs, &TabManager::workspaceUnsavedChangesChanged, this, &WorkspaceSwitcher::refresh);
    connect(tabs, &TabManager::documentIdentityChanged, this, &WorkspaceSwitcher::refresh);
}

QWidget* WorkspaceSwitcher::createStrip(QWidget* parent)
{
    auto* strip = new QWidget(parent);
    strip->setObjectName(QStringLiteral("workspaceIconStrip"));
    strip->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    auto* layout = new QHBoxLayout(strip);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    auto* bar = UiControls::tabBar(strip);
    bar->setObjectName(QStringLiteral("workspaceIconTabs"));
    bar->setProperty("compactIconTabs",true);
    bar->setAccessibleName(tr("Open workspaces"));
    bar->setExpanding(false);
    bar->setDrawBase(false);
    bar->setUsesScrollButtons(true);
    bar->setElideMode(Qt::ElideNone);
    bar->setIconSize(QSize(20, 20));
    bar->setMinimumWidth(48);
    bar->setFocusPolicy(Qt::StrongFocus);
    bar->setContextMenuPolicy(Qt::CustomContextMenu);
    bar->installEventFilter(this);
    bars.append(bar);
    layout->addWidget(bar, 1);
    connect(bar, &QTabBar::currentChanged, this, [this, bar](int index) {
        auto* arrows = arrowSource == bar ? bar : nullptr;
        arrowSource.clear();
        if (index >= 0) {
            auto* menu = qobject_cast<QMenu*>(bar->window());
            requestWorkspace(bar->tabData(index).toString(), false, menu, menu ? nullptr : arrows);
        }
    });
    connect(bar, &QWidget::customContextMenuRequested, this,
            [this, bar](const QPoint& point) { showContextMenu(bar, point); });

    auto* open = UiControls::railButton(strip);
    open->setObjectName(QStringLiteral("openWorkspaceButton"));
    open->setIcon(RoundedIcons::icon(RoundedIcons::OpenWorkspace));
    open->setToolTip(tr("Open workspace…"));
    open->setAccessibleName(open->toolTip());
    layout->addWidget(open);
    connect(open, &QToolButton::clicked, this, [this] {
        if (openWorkspace) openWorkspace();
    });
    refresh();
    return strip;
}

void WorkspaceSwitcher::refresh()
{
    if (!workspaces || bars.isEmpty()) return;
    const auto entries = workspaces->workspaceEntries();
    QStringList roots;
    roots.reserve(entries.size());
    for (const auto& entry : entries)
        roots.append(entry.path);
    const auto dirtyRoots = tabs ? tabs->workspacesWithUnsavedChanges(roots) : QSet<QString>{};
    QStringList captions;
    captions.reserve(entries.size());
    for (const auto& entry : entries) {
        const bool dirty = dirtyRoots.contains(entry.path);
        captions.append(tr("%1\n%2%3").arg(entry.alias, QDir::toNativeSeparators(entry.path),
            dirty ? tr("\nUnsaved changes") : QString()));
    }
    for (const auto& bar : bars) {
        if (!bar) continue;
        const QSignalBlocker blocker(bar);
        bool rebuild = bar->count() != entries.size();
        for (int i = 0; !rebuild && i < entries.size(); ++i)
            rebuild = bar->tabData(i).toString() != entries.at(i).path;
        if (rebuild) {
            if (press.bar == bar) press = {};
            while (bar->count()) bar->removeTab(bar->count() - 1);
            for (const auto& entry : entries) {
                const int index = bar->addTab(RoundedIcons::icon(RoundedIcons::Workspaces), QString());
                bar->setTabData(index, entry.path);
                bar->setTabWhatsThis(index, tr("Click to switch. Drag to link this workspace on the DeskGrid map. Right-click or middle-click to close."));
            }
        }
        for (int i = 0; i < entries.size(); ++i) {
            const auto& caption = captions.at(i);
            bar->setTabToolTip(i, caption);
            bar->setAccessibleTabName(i, caption);
        }
        bar->setCurrentIndex(workspaces->activeWorkspaceIndex());
        bar->setMinimumWidth(qMax(48,qMin(3,int(entries.size()))*(bar->iconSize().width()+24)));
        bar->setVisible(!entries.isEmpty());
        if (auto* strip=bar->parentWidget(); strip && strip->layout())
            strip->setMinimumWidth(strip->layout()->minimumSize().width());
    }
}

void WorkspaceSwitcher::requestWorkspace(const QString& path, bool close, QMenu* menu, QTabBar* arrowBar)
{
    std::shared_ptr<ArrowNavigation> arrows;
    if (arrowBar) {
        arrows = queuedArrows.lock();
        if (arrows && arrows->bar == arrowBar) {
            arrows->path = path;
            return;
        }
        arrows = std::make_shared<ArrowNavigation>(ArrowNavigation{arrowBar, path});
    }
    queuedArrows = arrows;
    // Resolve identity when dispatched: an earlier close can change every index.
    QTimer::singleShot(0, this, [this, path, close, menu = QPointer<QMenu>(menu), arrows] {
        if (!workspaces || !sessions) return;
        if (arrows && queuedArrows.lock() == arrows)
            queuedArrows.reset();
        const auto& target = arrows ? arrows->path : path;
        const auto entries = workspaces->workspaceEntries();
        for (int i = 0; i < entries.size(); ++i) {
            if (!EditorFileIdentity::same(entries.at(i).path, target)) continue;
            if (close) sessions->closeWorkspace(i);
            else if (sessions->switchWorkspace(i) && menu)
                menu->close();
            refresh();
            return;
        }
        refresh();
    });
}

void WorkspaceSwitcher::showContextMenu(QTabBar* bar, const QPoint& point)
{
    const int index = bar->tabAt(point);
    if (index < 0) return;
    const QString path = bar->tabData(index).toString();
    auto* menu = UiControls::menu(bar);
    menu->setObjectName(QStringLiteral("workspaceIconContextMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto* close = menu->addAction(RoundedIcons::icon(RoundedIcons::CloseWorkspace), tr("Close workspace"));
    close->setObjectName(QStringLiteral("closeWorkspaceAction"));
    connect(close, &QAction::triggered, this, [this, path] { requestWorkspace(path, true); });
    menu->popup(bar->mapToGlobal(point));
}

bool WorkspaceSwitcher::handleWorkspaceMouse(QTabBar* bar, QMouseEvent* mouse)
{
    const auto type = mouse->type();
    if (type == QEvent::MouseMove && press.bar != bar) return false;
    const int index = type == QEvent::MouseMove ? -1 : bar->tabAt(mouse->position().toPoint());
    if (type == QEvent::MouseButtonRelease && mouse->button() == Qt::MiddleButton && index >= 0) {
        requestWorkspace(bar->tabData(index).toString(), true);
        return true;
    }
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) {
        if (mouse->button() != Qt::LeftButton) return false;
        press = {};
        if (index < 0 || !bar->isTabEnabled(index)) return false;
        press = {bar, bar->tabData(index).toString(), mouse->globalPosition().toPoint()};
        return true;
    }
    if (press.bar != bar) return false;
    const bool reachedThreshold = (mouse->globalPosition().toPoint() - press.origin).manhattanLength()
        >= qMax(1, QApplication::startDragDistance());
    if (type == QEvent::MouseMove) {
        if (!(mouse->buttons() & Qt::LeftButton)) {
            press = {};
            return false;
        }
        if (!reachedThreshold) return true;

        const QString target = press.path;
        press = {}; // The native drag loop can dispatch further events on this bar.
        dragWorkspaceReference(bar, target);
        return true;
    }
    if (type == QEvent::MouseButtonRelease && mouse->button() == Qt::LeftButton) {
        const bool clicked = !reachedThreshold && index >= 0 && bar->tabData(index).toString() == press.path;
        press = {};
        if (clicked) {
            if (index != bar->currentIndex())
                bar->setCurrentIndex(index);
            else if (auto* menu = qobject_cast<QMenu*>(bar->window()); menu && workspaces
                     && workspaces->getWorkspacePath() == bar->tabData(index).toString())
                menu->close();
        }
        return true;
    }
    return false;
}

bool WorkspaceSwitcher::eventFilter(QObject* object, QEvent* event)
{
    auto* bar = qobject_cast<QTabBar*>(object);
    if (!bar) return QObject::eventFilter(object, event);
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::FocusOut
        || event->type() == QEvent::Hide) {
        queuedArrows.reset();
        arrowSource.clear();
    } else if (event->type() == QEvent::KeyRelease) {
        arrowSource.clear();
    }
    if (press.bar == bar && (event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse
                             || event->type() == QEvent::WindowDeactivate))
        press = {};
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick
        || event->type() == QEvent::MouseMove || event->type() == QEvent::MouseButtonRelease) {
        if (handleWorkspaceMouse(bar, static_cast<QMouseEvent*>(event))) return true;
    }
    if (event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape && press.bar == bar) press = {};
        const bool horizontal = key->key() == Qt::Key_Left || key->key() == Qt::Key_Right;
        arrowSource = horizontal && key->modifiers() == Qt::NoModifier && bar->hasFocus()
            && bar->isVisible() ? bar : nullptr;
        if (!arrowSource)
            queuedArrows.reset();
        if ((key->key() == Qt::Key_Delete || key->matches(QKeySequence::Close))
            && bar->currentIndex() >= 0) {
            requestWorkspace(bar->tabData(bar->currentIndex()).toString(), true);
            return true;
        }
    }
    return QObject::eventFilter(object, event);
}
