#include "deskgridsession.h"
#include "mainwindow.h"
#include "mycodeeditor.h"
#include "tabmanager.h"
#include "version.h"
#include "workspacemanager.h"

#include <QApplication>
#include <QDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QPointer>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QWindow>
#include <qt_windows.h>
#include <memory>
#include <utility>

namespace {
constexpr qsizetype maxFrame = 8192;

QJsonObject hello()
{
    return {{"event", "hello"}, {"contract", ZEROSLACK_DESKGRID_CONTRACT},
            {"pid", QString::number(QCoreApplication::applicationPid())}};
}

QByteArray frame(const QJsonObject& message)
{
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}

DWORD owner(HWND hwnd)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    return pid;
}

BOOL CALLBACK collectVisible(HWND hwnd, LPARAM data)
{
    if (owner(hwnd) == GetCurrentProcessId() && IsWindowVisible(hwnd))
        reinterpret_cast<QList<HWND>*>(data)->append(hwnd);
    return TRUE;
}

class DeskGridSession final : public QObject {
public:
    DeskGridSession(MainWindow& mainWindow, const QString& endpoint, QString workspace, QString sourceLocation)
        : window(mainWindow), root(std::move(workspace)), locator(std::move(sourceLocation)), minimum(window.minimumSize()) {
        QApplication::setQuitOnLastWindowClosed(false);
        socket.setReadBufferSize(maxFrame + 1);
        connect(&socket, &QLocalSocket::connected, this, [this] { send(hello()); });
        connect(&socket, &QLocalSocket::readyRead, this, &DeskGridSession::readCommands);
        connect(&socket, &QLocalSocket::disconnected, this, [this] {
            if (phase == Waiting) fail(tr("DeskGrid disconnected before the workspace opened. Retry the node."));
            else if (phase == Active || phase == Suspended) release();
        });
        connect(&socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError error) {
            if (phase == Waiting && error != QLocalSocket::PeerClosedError) fail(socket.errorString());
        });
        connect(&window, &MainWindow::closeFinished, this, [this](bool accepted) {
            if (phase == Closed) return;
            if (!accepted) {
                if (phase == Released) {
                    window.showNormal();
                    window.windowHandle()->show();
                } else send({{"event", "closeCanceled"}});
                return;
            }
            phase = Closed;
            send({{"event", "closed"}});
            QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        });
        deadline.setSingleShot(true);
        connect(&deadline, &QTimer::timeout, this, [this] { fail(tr("DeskGrid did not attach the window. Retry the node.")); });
        deadline.start(15000);
        socket.connectToServer(endpoint);
    }

    ~DeskGridSession() override {
        socket.disconnect(this);
        if (surface && window.windowHandle() && window.windowHandle()->parent() == surface.get())
            window.windowHandle()->setParent(nullptr);
    }

private:
    enum Phase { Waiting, Suspended, Active, Released, Closed };
    MainWindow& window;
    QString root, locator;
    QSize minimum;
    QLocalSocket socket;
    QTimer deadline;
    std::unique_ptr<QWindow> surface;
    HWND child = nullptr;
    Phase phase = Waiting;
    bool closing = false;
    bool firstActivation = true;
    QPointer<QWidget> savedFocus;
    QPointer<MyCodeEditor> scrolledEditor;
    QPoint savedScroll;
    QList<HWND> hiddenWindows;

    void send(const QJsonObject& message) {
        if (socket.state() == QLocalSocket::ConnectedState) {
            socket.write(frame(message));
            socket.flush();
        }
    }

    void fail(const QString& reason) {
        send({{"event", "error"}, {"message", reason}});
        if (phase == Waiting) {
            phase = Closed;
            deadline.stop();
            QTimer::singleShot(0, qApp, [] { QCoreApplication::exit(2); });
        }
    }

    void readCommands() {
        while (socket.canReadLine()) {
            const auto line = socket.readLine(maxFrame + 1);
            const auto message = QJsonDocument::fromJson(line);
            if (!line.endsWith('\n') || !message.isObject()) {
                fail(tr("Invalid DeskGrid session message. Reopen the node."));
                socket.disconnectFromServer();
                return;
            }
            // Normal close may enter a modal save dialog. Keep the channel available to release it.
            QTimer::singleShot(0, this, [this, command = message.object()] { dispatch(command); });
        }
        if (socket.bytesAvailable() > maxFrame) {
            fail(tr("DeskGrid session message is too large. Reopen the node."));
            socket.disconnectFromServer();
        }
    }

    void dispatch(const QJsonObject& message) {
        if (phase == Closed || phase == Released) return;
        const auto op = message.value("op").toString();
        if (op == "release") release();
        else if (phase == Waiting) {
            if (op == "attach") attach(message);
            else fail(tr("Attach the DeskGrid surface before opening the workspace."));
        } else if (op == "activate") activate();
        else if (op == "suspend") suspend();
        else if (op == "layout") { if (phase == Active) layout(); }
        else if (op == "state") sendState("state");
        else if (op == "close") closeApplication();
        else fail(tr("Unsupported DeskGrid session action: %1").arg(op));
    }

    void attach(const QJsonObject& command) {
        const HWND parent = reinterpret_cast<HWND>(command.value("parent").toString().toULongLong());
        const DWORD pid = command.value("parentPid").toString().toULong();
        ULONG serverPid = 0;
        if (!parent || !pid || pid == GetCurrentProcessId() || !IsWindow(parent) || owner(parent) != pid
            || !GetNamedPipeServerProcessId(reinterpret_cast<HANDLE>(socket.socketDescriptor()), &serverPid)
            || serverPid != pid || QGuiApplication::platformName() != "windows") {
            fail(tr("The window is not owned by this DeskGrid connection. Reopen the node."));
            return;
        }
        QString file;
        int line = 1, column = 1;
        if (!locator.isEmpty()) {
            const auto location = QJsonDocument::fromJson(locator.toUtf8()).object();
            file = location.value("file").toString();
            if (location.contains("line")) line = location.value("line").toInt(0);
            if (location.contains("column")) column = location.value("column").toInt(0);
            if (file.trimmed().isEmpty() || file.contains(QChar::Null) || line < 1 || column < 1) {
                fail(tr("Invalid source location. Supply a file and positive integer line and column, then retry."));
                return;
            }
        }
        surface.reset(QWindow::fromWinId(reinterpret_cast<WId>(parent)));
        if (!surface) { fail(tr("Windows could not open the DeskGrid surface.")); return; }
        window.setMinimumSize(0, 0);
        child = reinterpret_cast<HWND>(window.winId());
        window.windowHandle()->setParent(surface.get());
        if (GetParent(child) != parent || !(GetWindowLongPtrW(child, GWL_STYLE) & WS_CHILD)) {
            fail(tr("Windows could not attach the ZeroSlack window. Reopen the node."));
            return;
        }
        for (const auto* name : {"windowMinimizeButton", "windowMaximizeButton"})
            if (auto* button = window.findChild<QToolButton*>(name)) button->hide();
        layout();
        const QString error = window.openDeskGridTarget(root, file, line, column);
        if (!error.isEmpty()) { fail(error); return; }
        if (phase != Waiting || socket.state() != QLocalSocket::ConnectedState) return;
        deadline.stop();
        phase = Suspended;
        send({{"event", "ready"}, {"hwnd", QString::number(reinterpret_cast<quintptr>(child))}});
    }

    void layout() {
        RECT bounds{};
        if (surface && GetClientRect(reinterpret_cast<HWND>(surface->winId()), &bounds)
            && bounds.right > 0 && bounds.bottom > 0)
            SetWindowPos(child, nullptr, 0, 0, bounds.right, bounds.bottom, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void restoreDialogs() {
        for (auto it = hiddenWindows.crbegin(); it != hiddenWindows.crend(); ++it)
            if (owner(*it) == GetCurrentProcessId()) ShowWindow(*it, SW_SHOWNA);
        hiddenWindows.clear();
    }

    void activate() {
        const bool resuming = phase == Suspended;
        phase = Active;
        window.show();
        ShowWindow(child, SW_SHOWNA);
        layout();
        auto* editor = window.tabManager->getCurrentEditor();
        if (resuming) {
            restoreDialogs();
            if (editor && editor == scrolledEditor) {
                editor->horizontalScrollBar()->setValue(savedScroll.x());
                editor->verticalScrollBar()->setValue(savedScroll.y());
            } else if (firstActivation && editor && !locator.isEmpty()) editor->centerCursor();
        }
        if (auto* modal = QApplication::activeModalWidget()) {
            modal->raise();
            modal->activateWindow();
        } else {
            QWidget* target = resuming && savedFocus ? savedFocus.data() : window.focusWidget();
            if (firstActivation && editor) target = editor;
            if (!target || !target->isVisible()) target = editor && editor->isVisible() ? static_cast<QWidget*>(editor) : &window;
            SetFocus(reinterpret_cast<HWND>(target->effectiveWinId()));
            target->setFocus(Qt::OtherFocusReason);
        }
        firstActivation = false;
        sendState("activated");
    }

    void suspend() {
        if (phase == Active) {
            phase = Suspended;
            savedFocus = window.focusWidget();
            scrolledEditor = window.tabManager->getCurrentEditor();
            if (scrolledEditor) savedScroll = {scrolledEditor->horizontalScrollBar()->value(), scrolledEditor->verticalScrollBar()->value()};
            if (auto* popup = QApplication::activePopupWidget()) popup->close();
            EnumWindows(collectVisible, reinterpret_cast<LPARAM>(&hiddenWindows));
            for (auto hwnd : std::as_const(hiddenWindows)) ShowWindow(hwnd, SW_HIDE);
            ShowWindow(child, SW_HIDE);
        }
        sendState("suspended");
    }

    void sendState(const QString& event) {
        QJsonObject state{{"event", event}, {"workspace", window.workspaceManager->getWorkspacePath()},
                          {"dirty", window.tabManager->hasUnsavedChanges()}};
        if (auto* editor = window.tabManager->getCurrentEditor()) {
            const auto cursor = editor->textCursor();
            state.insert("file", editor->documentFileName());
            state.insert("line", cursor.blockNumber() + 1);
            state.insert("column", cursor.positionInBlock() + 1);
            state.insert("scrollX", editor->horizontalScrollBar()->value());
            state.insert("scrollY", editor->verticalScrollBar()->value());
        }
        if (auto* modal = QApplication::activeModalWidget()) state.insert("modal", modal->windowTitle());
        send(state);
    }

    void closeApplication() {
        if (closing) return;
        if (QApplication::activeModalWidget()) {
            send({{"event", "closeCanceled"}, {"message", tr("Finish the open ZeroSlack dialog first.")}});
            return;
        }
        if (phase == Suspended) activate();
        closing = true;
        window.close(); // MainWindow owns all document, external-change and component close decisions.
        closing = false;
    }

    void release() {
        const bool attached = phase != Waiting;
        phase = Released;
        deadline.stop();
        if (surface && window.windowHandle()) {
            auto* handle = window.windowHandle();
            // A lost host can destroy the platform HWND before the pipe reports disconnection.
            if (owner(child) != GetCurrentProcessId()) handle->destroy();
            window.hide();
            handle->setParent(nullptr);
            surface.reset();
            child = reinterpret_cast<HWND>(window.winId());
            if (owner(child) != GetCurrentProcessId() || GetAncestor(child, GA_ROOT) != child
                || (GetWindowLongPtrW(child, GWL_STYLE) & WS_CHILD)) {
                handle->destroy();
                handle->create();
                child = reinterpret_cast<HWND>(window.winId());
            }
        }
        send({{"event", "released"}, {"hwnd", QString::number(reinterpret_cast<quintptr>(child))}});
        if (!attached) {
            QTimer::singleShot(0, qApp, &QCoreApplication::quit);
            return;
        }
        window.setMinimumSize(minimum);
        for (const auto* name : {"windowMinimizeButton", "windowMaximizeButton"})
            if (auto* button = window.findChild<QToolButton*>(name)) button->show();
        restoreDialogs();
        auto* modal = QApplication::activeModalWidget();
        if (closing || modal || window.tabManager->hasUnsavedChanges()) {
            window.showNormal();
            if (modal) { modal->raise(); modal->activateWindow(); }
        }
        if (!closing && !modal) QTimer::singleShot(0, this, &DeskGridSession::closeApplication);
    }
};
}

int ZeroSlack::runDeskGridSession(QMainWindow& window, const QString& endpoint, const QString& workspace, const QString& locator)
{
    auto* app = qobject_cast<MainWindow*>(&window);
    if (!app) return reportDeskGridStartupError(endpoint, QObject::tr("The full ZeroSlack application is required."));
    DeskGridSession session(*app, endpoint, workspace, locator);
    return QApplication::exec();
}

int ZeroSlack::reportDeskGridStartupError(const QString& endpoint, const QString& message)
{
    qWarning().noquote() << message;
    QLocalSocket socket;
    if (!endpoint.isEmpty()) {
        socket.connectToServer(endpoint);
        if (socket.waitForConnected(1500)) {
            socket.write(frame(hello()) + frame({{"event", "error"}, {"message", message}}));
            socket.flush();
            if (socket.bytesToWrite()) socket.waitForBytesWritten(1000);
        }
    }
    return 2;
}
