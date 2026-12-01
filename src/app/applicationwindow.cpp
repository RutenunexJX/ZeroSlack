#include <zeroslack/ui/applicationwindow.h>
#include "mainwindow.h"
#include "editorfileidentity.h"
#include "mycodeeditor.h"
#include "navigationcommandcoordinator.h"
#include "tabmanager.h"
#include "workspacemanager.h"
#include "workspacesessioncoordinator.h"
#include <QDir>
#include <QFileInfo>
#include <QTextBlock>

namespace ZeroSlack {
std::unique_ptr<QMainWindow> createApplicationWindow()
{
    return std::make_unique<MainWindow>();
}

bool openApplicationDocument(QMainWindow& window, const QString& fileName)
{
    auto* application = qobject_cast<MainWindow*>(&window);
    if (!application || !application->tabManager || fileName.isEmpty())
        return false;
    return application->tabManager->openFileInTab(fileName);
}
}

QString MainWindow::openDeskGridTarget(const QString& workspace, const QString& file, int line, int column)
{
    if (workspace.isEmpty() || !QDir::isAbsolutePath(workspace) || !QFileInfo(workspace).isDir())
        return tr("Workspace folder unavailable: %1. Choose an existing workspace and retry.").arg(workspace);
    const QString root = EditorFileIdentity::physicalPath(workspace);
    QString source;
    if (!file.isEmpty()) {
        const QFileInfo info(QDir(root), QDir::fromNativeSeparators(file));
        if (!info.isFile() || !info.isReadable())
            return tr("Cannot read %1 in %2. Choose an existing source file and retry.").arg(file, root);
        source = EditorFileIdentity::physicalPath(info.absoluteFilePath());
        const QString relative = QDir(root).relativeFilePath(source);
        if (relative == ".." || relative.startsWith("../") || !QDir::isRelativePath(relative))
            return tr("The source file %1 is outside %2. Choose a file inside the workspace.").arg(file, root);
    }
    QString reason;
    const auto failure = connect(workspaceManager.get(), &WorkspaceManager::workspaceActivationFailed,
                                 this, [&reason](const QString&, const QString& detail) { reason = detail; });
    const bool opened = workspaceSessionCoordinator->openWorkspace(root, false);
    disconnect(failure);
    if (!opened || !EditorFileIdentity::same(workspaceManager->getWorkspacePath(), root))
        return tr("Could not open workspace %1. %2").arg(root, reason);
    if (source.isEmpty()) return {};
    if (!tabManager->openSourceFileInTab(source, reason))
        return tr("Could not open %1 as source code. %2 Update the target and retry.").arg(source, reason);
    auto* editor = tabManager->getCurrentEditor();
    if (!editor || !EditorFileIdentity::same(editor->documentFileName(), source))
        return tr("Could not activate source file %1. Choose a text source file and retry.").arg(source);
    const auto block = editor->document()->findBlockByNumber(line - 1);
    if (!block.isValid() || column < 1 || column > block.length())
        return tr("Location %1:%2:%3 no longer exists. Update the line and column, then retry.").arg(source).arg(line).arg(column);
    navigationCommandCoordinator->navigateEditorToLine(editor, line, column);
    editor->flashLine(line);
    return {};
}
