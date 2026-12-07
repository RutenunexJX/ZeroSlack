#include "projectmodel.h"
#include <zeroslack/text/pathcase.h>
#include "../common/defaultsourceextensions.h"

#include <QDir>
#include <QDataStream>
#include <QIODevice>
#include <QFileInfo>
#include <QSet>

ProjectModel::ProjectModel(QObject* parent)
    : QObject(parent)
{
    qRegisterMetaType<ProjectSnapshot>("ProjectSnapshot");
}

ProjectModel::~ProjectModel() = default;

void ProjectModel::setWorkspaceRoot(const QString& rootPath)
{
    const QString normalized = pathRules.normalizePath(rootPath);
    if (current.workspaceRoot == normalized)
        return;

    current.workspaceRoot = normalized;
    if (current.fileExtensions.isEmpty())
        current.fileExtensions = pathRules.defaultFileExtensions();
    if (!includeDirsExplicit)
        current.includeDirs = normalized.isEmpty() ? QStringList() : QStringList{normalized};
    publishChanged();
}

void ProjectModel::setWorkspaceState(const QString& rootPath,
                                     const QStringList& scannedFiles)
{
    const QString normalized = pathRules.normalizePath(rootPath);
    const QStringList normalizedFiles =
        pathRules.uniqueSorted(pathRules.normalizePathList(scannedFiles));
    if (current.workspaceRoot == normalized
        && rawScannedFiles == normalizedFiles) {
        return;
    }

    current = ProjectSnapshot();
    rawScannedFiles.clear();
    includeDirsExplicit = false;
    current.workspaceRoot = normalized;
    current.fileExtensions = pathRules.defaultFileExtensions();
    if (!includeDirsExplicit) {
        current.includeDirs =
            normalized.isEmpty() ? QStringList() : QStringList{normalized};
    }
    applyScannedFiles(normalizedFiles);
    publishChanged();
}

void ProjectModel::closeProject()
{
    if (!current.isOpen())
        return;

    notifyWorkspaceClosed(current.workspaceRoot);
    current = ProjectSnapshot();
    rawScannedFiles.clear();
    includeDirsExplicit = false;
    emit projectClosed();
    publishChanged();
}

void ProjectModel::notifyWorkspaceClosed(const QString& rootPath)
{
    emit workspaceDiscarded(pathRules.normalizePath(rootPath));
}

void ProjectModel::setWorkspaceState(const ProjectSnapshot& workspace)
{
    // A workspace activation publishes exactly one fully configured revision.
    current = ProjectSnapshot();
    current.workspaceRoot = pathRules.normalizePath(workspace.workspaceRoot);
    current.sourceDiscoveryComplete = workspace.sourceDiscoveryComplete;
    rawScannedFiles = pathRules.uniquePreservingOrder(
        pathRules.normalizePathList(workspace.allFiles));
    setWorkspaceConfiguration(workspace.includeDirs, workspace.defines,
                              workspace.fileExtensions, workspace.topModule,
                              workspace.ignoredPaths);
}

void ProjectModel::setScannedFiles(const QStringList& files, bool discoveryComplete)
{
    const auto normalized = pathRules.uniquePreservingOrder(pathRules.normalizePathList(files));
    if (rawScannedFiles == normalized && current.sourceDiscoveryComplete == discoveryComplete)
        return;
    current.sourceDiscoveryComplete = discoveryComplete;
    applyScannedFiles(normalized);
    publishChanged();
}

void ProjectModel::applyScannedFiles(const QStringList& files)
{
    rawScannedFiles = pathRules.uniquePreservingOrder(pathRules.normalizePathList(files));
    QStringList acceptedFiles;
    acceptedFiles.reserve(rawScannedFiles.size());
    for (const QString& filePath : std::as_const(rawScannedFiles)) {
        if (!pathRules.isIgnored(filePath, current.ignoredPaths))
            acceptedFiles.append(filePath);
    }

    QStringList svFiles;
    QHash<QString, SymbolTaxonomy::SourceRole> sourceRoles;
    svFiles.reserve(acceptedFiles.size());
    for (const QString& filePath : std::as_const(acceptedFiles)) {
        const SymbolTaxonomy::SourceRole sourceRole =
            pathRules.sourceRoleForFile(filePath);
        if (sourceRole != SymbolTaxonomy::SourceRole::Unknown)
            sourceRoles.insert(filePath, sourceRole);
        if (pathRules.isSystemVerilogFile(filePath, current.fileExtensions))
            svFiles.append(filePath);
    }

    current.allFiles = acceptedFiles;
    current.systemVerilogFiles = svFiles;
    current.sourceRoles = sourceRoles;
    if (!includeDirsExplicit)
        current.includeDirs = pathRules.defaultIncludeDirsForFiles(
            current.workspaceRoot,
            acceptedFiles);
}

void ProjectModel::setIgnoredPaths(const QStringList& paths)
{
    current.ignoredPaths =
        pathRules.uniqueSorted(pathRules.normalizePathList(paths));
    // Filtering changes even when the discovery list itself is unchanged.
    applyScannedFiles(rawScannedFiles);
    publishChanged();
}

void ProjectModel::setWorkspaceConfiguration(
    const QStringList& includeDirs,
    const QHash<QString, QString>& defines,
    const QStringList& fileExtensions,
    const QString& topModule,
    const QStringList& ignoredPaths)
{
    includeDirsExplicit = true;
    current.includeDirs =
        pathRules.uniquePreservingOrder(pathRules.normalizePathList(includeDirs));
    current.defines = pathRules.normalizeDefines(defines);
    current.fileExtensions = pathRules.normalizeFileExtensions(fileExtensions);
    if (!current.explicitDesignSelection) current.topModule = topModule.trimmed();
    current.ignoredPaths =
        pathRules.uniqueSorted(pathRules.normalizePathList(ignoredPaths));
    applyScannedFiles(rawScannedFiles);
    publishChanged();
}

ProjectSnapshot ProjectModel::snapshot() const
{
    return current;
}

void ProjectModel::setActiveDesignProject(const QString& id, const QString& module, const QString& file)
{
    if (current.explicitDesignSelection && current.activeDesignProjectId == id
        && current.activeDesignTopModule == module && current.activeDesignTopFile == file) return;
    current.explicitDesignSelection = true;
    current.activeDesignProjectId = id;
    current.activeDesignTopFile = file;
    current.activeDesignTopModule = module;
    // A selected project is an editor context, not a restriction on workspace
    // elaboration: inactive Design roots must retain their own instance trees.
    current.topModule.clear();
    publishChanged();
}

QString ProjectModel::workspaceRoot() const
{
    return current.workspaceRoot;
}

QStringList ProjectModel::allFiles() const
{
    return current.allFiles;
}

QStringList ProjectModel::systemVerilogFiles() const
{
    return current.systemVerilogFiles;
}

QStringList ProjectModel::fileExtensions() const
{
    return current.fileExtensions;
}

SymbolTaxonomy::SourceRole ProjectModel::sourceRoleForFile(
    const QString& filePath) const
{
    return current.sourceRoles.value(
        pathRules.normalizePath(filePath),
        SymbolTaxonomy::SourceRole::Unknown);
}

QStringList ProjectModel::designSourceFiles() const
{
    return current.designSourceFiles();
}

QStringList ProjectModel::headerSourceFiles() const
{
    return current.headerSourceFiles();
}

QStringList ProjectModel::ignoredPaths() const
{
    return current.ignoredPaths;
}

bool ProjectModel::isOpen() const
{
    return current.isOpen();
}

bool ProjectModel::containsFile(const QString& filePath) const
{
    return current.allFiles.contains(pathRules.normalizePath(filePath));
}

QString ProjectModel::ProjectPathRules::normalizePath(const QString& path) const
{
    if (path.isEmpty())
        return QString();
    return QDir::cleanPath(QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath()));
}

QStringList ProjectModel::ProjectPathRules::normalizePathList(
    const QStringList& paths) const
{
    QStringList normalized;
    normalized.reserve(paths.size());
    for (const QString& path : paths) {
        const QString clean = normalizePath(path);
        if (!clean.isEmpty())
            normalized.append(clean);
    }
    return normalized;
}

QStringList ProjectModel::ProjectPathRules::uniqueSorted(QStringList values) const
{
    values = uniquePreservingOrder(values);
    values.sort(Qt::CaseInsensitive);
    return values;
}

QStringList ProjectModel::ProjectPathRules::uniquePreservingOrder(
    const QStringList& values) const
{
    QStringList result;
    QSet<QString> seen;
    const PathCase::Scope directoryModes;
    result.reserve(values.size());
    for (const QString& value : values) {
        const QString key = PathCase::Scope::key(value);
        if (value.isEmpty() || seen.contains(key))
            continue;
        seen.insert(key);
        result.append(value);
    }
    return result;
}

QStringList ProjectModel::ProjectPathRules::defaultIncludeDirsForFiles(
    const QString& workspaceRoot,
    const QStringList& files) const
{
    QStringList dirs;
    if (!workspaceRoot.isEmpty())
        dirs.append(workspaceRoot);

    for (const QString& filePath : files) {
        const QString suffix = QFileInfo(filePath).suffix().toLower();
        if (suffix == QLatin1String("svh") || suffix == QLatin1String("vh"))
            dirs.append(QFileInfo(filePath).absolutePath());
    }
    return uniqueSorted(dirs);
}

QStringList ProjectModel::ProjectPathRules::defaultFileExtensions() const
{
    return SourceFiles::defaultExtensions();
}

QStringList ProjectModel::ProjectPathRules::normalizeFileExtensions(
    const QStringList& extensions) const
{
    QStringList normalized;
    normalized.reserve(extensions.size());
    for (QString extension : extensions) {
        extension = extension.trimmed().toLower();
        if (extension.isEmpty())
            continue;
        if (!extension.startsWith(QLatin1Char('.')))
            extension.prepend(QLatin1Char('.'));
        normalized.append(extension);
    }
    normalized.removeDuplicates();
    return normalized.isEmpty() ? defaultFileExtensions() : normalized;
}

QHash<QString, QString> ProjectModel::ProjectPathRules::normalizeDefines(
    const QHash<QString, QString>& defines) const
{
    QHash<QString, QString> normalized;
    for (auto it = defines.cbegin(); it != defines.cend(); ++it) {
        const QString key = it.key().trimmed();
        if (key.isEmpty())
            continue;
        normalized.insert(key, it.value().trimmed());
    }
    return normalized;
}

bool ProjectModel::ProjectPathRules::isIgnored(
    const QString& filePath,
    const QStringList& ignoredPaths) const
{
    const QString normalized = normalizePath(filePath);
    for (const QString& ignored : ignoredPaths) {
        if (normalized == ignored || normalized.startsWith(ignored + QLatin1Char('/')))
            return true;
    }
    return false;
}

bool ProjectModel::ProjectPathRules::isSystemVerilogFile(
    const QString& filePath,
    const QStringList& fileExtensions) const
{
    if (filePath.isEmpty())
        return false;

    const QString extension =
        QStringLiteral(".%1").arg(QFileInfo(filePath).suffix().toLower());
    return fileExtensions.contains(extension, Qt::CaseInsensitive);
}

SymbolTaxonomy::SourceRole ProjectModel::ProjectPathRules::sourceRoleForFile(
    const QString& filePath) const
{
    return SymbolTaxonomy::sourceRoleForFileName(filePath);
}

void ProjectModel::publishChanged()
{
    current.revision = ++revisionCounter;
    emit projectChanged(current);
}
