#include "simulationcommandservice.h"
#include "editorsemanticcontextservice.h"
#include "mycodeeditor.h"
#include "shareddocument.h"
#include "tabmanager.h"
#include "templatemanagerdialog.h"
#include "usertemplateservice.h"
#include "workspacemanager.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QTemporaryDir>

SimulationCommandService::SimulationCommandService(TabManager *t, WorkspaceManager *w, QWidget *parent)
    : QObject(parent), tabs(t), workspaces(w), owner(parent)
{
}

SimulationCommandRequest SimulationCommandService::currentRequest() const
{
    SimulationCommandRequest request;
    auto *editor = tabs ? tabs->getCurrentEditor() : nullptr;
    if (!editor)
        return request;
    auto &context = request.context;
    context.editorAvailable = true;
    context.fileName = editor->documentFileName();
    context.documentText = editor->cachedDocumentText();
    context.cursorPosition = editor->textCursor().position();
    context.readOnly = editor->documentReadOnly();
    context.documentRevision = editor->document()->revision();
    const auto semantic = editor->editorSemanticContextForPosition(-1, true);
    context.moduleName = semantic.moduleName;
    context.packageName = semantic.packageName;
    context.cursorLine = semantic.cursorLine;
    if (const auto *shared = tabs->sharedDocumentForEditor(editor))
    {
        context.documentInstance = shared->instanceSerial();
        context.documentTextRevision = shared->textRevision();
    }
    if (workspaces)
        request.orderedFiles = workspaces->projectSnapshot().designSourceFiles();
    if (!request.orderedFiles.contains(context.fileName))
        request.orderedFiles << context.fileName;
    if (workspaces)
    {
        const auto project = workspaces->projectSnapshot();
        request.includeDirectories = project.includeDirs;
        request.defines = project.defines;
    }
    for (const auto *open : tabs->openEditors())
        if (!open->documentFileName().isEmpty())
            request.contents.insert(open->documentFileName(), open->cachedDocumentText());
    request.roles = editor->templateSignalRoles();
    return request;
}
QString SimulationCommandService::materializeSupport(const QString &workspace, const QString &kind,
                                                     QStringList *files)
{
    if (workspace.isEmpty())
        return QStringLiteral("Open a workspace for the simulation support package.");
    const bool print = kind == "print";
    const QStringList names = print ? QStringList{"zeroslack_events_package.sv"}
                                    : QStringList{"tb_signal_package.sv",
                                                  "tb_reset_package.sv",
                                                  "tb_sequence_package.sv",
                                                  "tb_random_package.sv",
                                                  "LICENSE",
                                                  "NOTICE",
                                                  "THIRD-PARTY-NOTICES.md"};
    QMap<QString, QByteArray> contents;
    QCryptographicHash identity(QCryptographicHash::Sha256);
    for (const auto &name : names)
    {
        QFile resource(QStringLiteral(":/simulation/") +
                       (print ? QString() : QStringLiteral("tb-behaviors/")) + name);
        if (!resource.open(QIODevice::ReadOnly))
            return QStringLiteral("Bundled support source is unavailable: %1").arg(name);
        const auto data = resource.readAll();
        identity.addData(name.toUtf8());
        identity.addData(data);
        contents.insert(name, data);
    }
    const auto parent = QDir(workspace).filePath(".zeroslack/packages");
    const auto target = QDir(parent).filePath(
        (print ? QStringLiteral("simulation-events-") : QStringLiteral("tb-behaviors-")) +
        QString::fromLatin1(identity.result().toHex().left(16)));
    if (!QFileInfo::exists(target))
    {
        if (!QDir().mkpath(parent))
            return QStringLiteral("Cannot create the support package directory.");
        QTemporaryDir staging(QDir(parent).filePath("prepare-XXXXXX"));
        if (!staging.isValid())
            return QStringLiteral("Cannot stage the support package.");
        for (auto it = contents.cbegin(); it != contents.cend(); ++it)
        {
            QSaveFile file(QDir(staging.path()).filePath(it.key()));
            file.setDirectWriteFallback(false);
            if (!file.open(QIODevice::WriteOnly) || file.write(it.value()) != it.value().size() ||
                !file.commit())
                return QStringLiteral("Cannot save the support package; previous files were retained.");
        }
        if (!QDir().rename(staging.path(), target) && !QFileInfo(target).isDir())
            return QStringLiteral("The package destination changed. Retry without replacing existing files.");
    }
    for (const auto &name : names)
    {
        const auto path = QDir(target).filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.readAll() != contents.value(name))
            return QStringLiteral("The bundled package copy was edited. Bind that copy as a user command or "
                                  "restore it explicitly; it was not overwritten.");
        if (name.endsWith(".sv"))
            files->append(path);
    }
    return {};
}
void SimulationCommandService::manage()
{
    if (auto *existing = owner ? owner->findChild<TemplateManagerDialog *>() : nullptr)
    {
        existing->show();
        existing->raise();
        existing->activateWindow();
        return;
    }
    auto *dialog = new TemplateManagerDialog(UserTemplateService::getInstance(), currentRequest(),
                                             workspaces ? workspaces->getWorkspacePath() : QString(), owner);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (workspaces)
    {
        connect(workspaces, &WorkspaceManager::workspaceActivated, dialog, &QDialog::reject);
        connect(workspaces, &WorkspaceManager::workspaceClosed, dialog, &QDialog::reject);
    }
    dialog->show();
}
