#include "workspaceconfigurationservice.h"
#include <zeroslack/text/pathcase.h>
#include "../common/defaultsourceextensions.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>
#include <QSet>
#include <QLockFile>
#include <QCryptographicHash>

namespace {
constexpr const char* kProjectSchema =
    "ZeroSlack.ProjectConfiguration";
constexpr const char* kLegacySchema =
    "ZeroSlack.WorkspaceSessionState";
constexpr const char* kProjectDirectory =
    ".zeroslack";
constexpr const char* kProjectFile =
    "project.json";
constexpr const char* kLegacyFile = ".zs";

bool validConfigurationFields(const QJsonObject& object, bool legacy)
{
    const auto pathsValid = [legacy](const QJsonValue& value) {
        if (value.isUndefined()) return true;
        if (!value.isArray()) return false;
        for (const auto& item : value.toArray()) {
            if (item.isString()) continue;
            if (!legacy || !item.isObject()) return false;
            const auto path = item.toObject();
            if (!path.value("path").isString()
                || (path.contains("relative") && !path.value("relative").isBool())) return false;
        }
        return true;
    };
    if (!pathsValid(object.value("includeDirs")) || !pathsValid(object.value("ignoredDirs"))) return false;
    if (object.contains("fileExtensions")) {
        if (!object.value("fileExtensions").isArray()) return false;
        for (const auto& value : object.value("fileExtensions").toArray())
            if (!value.isString()) return false;
    }
    if (object.contains("topModule") && !object.value("topModule").isString()) return false;
    if (object.contains("defines")) {
        if (!object.value("defines").isObject()) return false;
        const auto defines = object.value("defines").toObject();
        for (auto it = defines.begin(); it != defines.end(); ++it)
            if (it.key().trimmed().isEmpty() || !it.value().isString()) return false;
    }
    if (object.contains("virtualSourceGroups")) {
        if (!object.value("virtualSourceGroups").isArray()) return false;
        QSet<QString> names;
        for (const auto& value : object.value("virtualSourceGroups").toArray()) {
            if (!value.isObject()) return false;
            const auto group = value.toObject();
            const auto name = group.value("name").toString().trimmed().toCaseFolded();
            if (name.isEmpty() || names.contains(name) || !group.value("files").isArray()) return false;
            names.insert(name);
            for (const auto& file : group.value("files").toArray())
                if (!file.isString()) return false;
        }
    }
    return true;
}

QString pathKey(const QString& path)
{
    return PathCase::Scope::key(path);
}

QString normalizePath(const QString& path)
{
    if (path.trimmed().isEmpty())
        return QString();
    return QDir::cleanPath(
        QDir::fromNativeSeparators(
            QFileInfo(path).absoluteFilePath()));
}

bool isInsideRoot(const QString& root,
                  const QString& path)
{
    const QString cleanRoot = normalizePath(root);
    const QString cleanPath = normalizePath(path);
    if (cleanRoot.isEmpty() || cleanPath.isEmpty())
        return false;
    const QString prefix =
        cleanRoot.endsWith(QLatin1Char('/'))
        ? cleanRoot
        : cleanRoot + QLatin1Char('/');
    return pathKey(cleanPath) == pathKey(cleanRoot)
        || pathKey(cleanPath).startsWith(
            pathKey(prefix));
}

QStringList uniquePreservingOrder(
    const QStringList& values)
{
    QStringList result;
    QSet<QString> seen;
    const PathCase::Scope directoryModes;
    result.reserve(values.size());
    for (const QString& value : values) {
        const QString key = pathKey(value);
        if (value.isEmpty() || seen.contains(key))
            continue;
        seen.insert(key);
        result.append(value);
    }
    return result;
}

QStringList normalizePaths(const QStringList& paths)
{
    QStringList normalized;
    normalized.reserve(paths.size());
    for (const QString& path : paths) {
        const QString clean = normalizePath(path);
        if (!clean.isEmpty())
            normalized.append(clean);
    }
    return uniquePreservingOrder(normalized);
}

QStringList normalizeFileExtensions(
    const QStringList& extensions)
{
    QStringList normalized;
    normalized.reserve(extensions.size());
    for (QString extension : extensions) {
        extension = extension.trimmed().toLower();
        if (extension.isEmpty())
            continue;
        if (!extension.startsWith(
                QLatin1Char('.'))) {
            extension.prepend(QLatin1Char('.'));
        }
        normalized.append(extension);
    }
    normalized.removeDuplicates();
    return normalized.isEmpty()
        ? WorkspaceConfigurationService::
              defaultFileExtensions()
        : normalized;
}

QHash<QString, QString> normalizeDefines(
    const QHash<QString, QString>& defines)
{
    QHash<QString, QString> normalized;
    for (auto it = defines.cbegin();
         it != defines.cend();
         ++it) {
        const QString key = it.key().trimmed();
        if (!key.isEmpty()) {
            normalized.insert(
                key, it.value().trimmed());
        }
    }
    return normalized;
}

QJsonObject definesObject(
    const QHash<QString, QString>& defines)
{
    QJsonObject object;
    QStringList keys = defines.keys();
    keys.sort(Qt::CaseInsensitive);
    for (const QString& key : keys)
        object.insert(key, defines.value(key));
    return object;
}

QHash<QString, QString> definesFromObject(
    const QJsonObject& object)
{
    QHash<QString, QString> defines;
    for (auto it = object.begin();
         it != object.end();
         ++it) {
        const QString key = it.key().trimmed();
        if (!key.isEmpty()) {
            defines.insert(
                key,
                it.value().toString().trimmed());
        }
    }
    return normalizeDefines(defines);
}

QString relativeProjectPath(const QString& root,
                            const QString& path)
{
    const QString cleanRoot = normalizePath(root);
    const QString cleanPath = normalizePath(path);
    if (cleanRoot.isEmpty() || cleanPath.isEmpty())
        return QString();
    QString relative =
        QDir(cleanRoot).relativeFilePath(cleanPath);
    relative =
        QDir::cleanPath(
            QDir::fromNativeSeparators(relative));
    return relative.isEmpty()
        ? QStringLiteral(".")
        : relative;
}

QJsonArray relativePathArray(
    const QString& root,
    const QStringList& paths)
{
    QJsonArray array;
    for (const QString& path : paths) {
        const QString relative =
            relativeProjectPath(root, path);
        if (!relative.isEmpty())
            array.append(relative);
    }
    return array;
}

QJsonArray virtualSourceGroupsArray(
    const QString& root,
    const QList<WorkspaceVirtualSourceGroup>& groups)
{
    QJsonArray array;
    for (const WorkspaceVirtualSourceGroup& group : groups) {
        QJsonObject object;
        object.insert(
            QStringLiteral("name"),
            group.name);
        object.insert(
            QStringLiteral("files"),
            relativePathArray(root, group.files));
        array.append(object);
    }
    return array;
}

QString resolveRelativePath(const QString& root,
                            const QString& stored)
{
    if (stored.trimmed().isEmpty())
        return QString();
    return normalizePath(
        QDir(root).absoluteFilePath(stored));
}

QStringList pathsFromPortableArray(
    const QString& root,
    const QJsonArray& array)
{
    QStringList paths;
    for (const QJsonValue& value : array) {
        const QString path =
            resolveRelativePath(root,
                                value.toString());
        if (!path.isEmpty())
            paths.append(path);
    }
    return uniquePreservingOrder(paths);
}

QList<WorkspaceVirtualSourceGroup>
virtualSourceGroupsFromArray(
    const QString& root,
    const QJsonArray& array)
{
    QList<WorkspaceVirtualSourceGroup> groups;
    groups.reserve(array.size());
    for (const QJsonValue& value : array) {
        if (!value.isObject())
            continue;
        const QJsonObject object = value.toObject();
        WorkspaceVirtualSourceGroup group;
        group.name =
            object.value(
                QStringLiteral("name"))
                .toString();
        group.files =
            pathsFromPortableArray(
                root,
                object.value(
                    QStringLiteral("files"))
                    .toArray());
        groups.append(group);
    }
    return groups;
}

QList<WorkspaceVirtualSourceGroup>
normalizeVirtualSourceGroups(
    const QString& root,
    const QList<WorkspaceVirtualSourceGroup>& groups)
{
    QList<WorkspaceVirtualSourceGroup> normalized;
    QSet<QString> seenNames;
    for (const WorkspaceVirtualSourceGroup& source : groups) {
        WorkspaceVirtualSourceGroup group;
        group.name = source.name.trimmed();
        const QString nameKey =
            group.name.toCaseFolded();
        if (group.name.isEmpty()
            || seenNames.contains(nameKey)) {
            continue;
        }
        seenNames.insert(nameKey);

        const QStringList files =
            normalizePaths(source.files);
        for (const QString& file : files) {
            if (isInsideRoot(root, file))
                group.files.append(file);
        }
        normalized.append(group);
    }
    return normalized;
}

QString resolveLegacyPath(
    const QString& root,
    const QJsonValue& value,
    QStringList* externalPaths)
{
    QString path;
    bool relative = true;
    if (value.isObject()) {
        const QJsonObject object =
            value.toObject();
        path = object.value(
            QStringLiteral("path")).toString();
        relative = object.value(
            QStringLiteral("relative"))
                       .toBool(true);
    } else {
        path = value.toString();
        relative = !QFileInfo(path).isAbsolute();
    }
    if (path.trimmed().isEmpty())
        return QString();
    const QString clean = normalizePath(
        relative
            ? QDir(root).absoluteFilePath(path)
            : path);
    if (!relative
        && externalPaths
        && !isInsideRoot(root, clean)) {
        externalPaths->append(clean);
    }
    return clean;
}

QStringList pathsFromLegacyArray(
    const QString& root,
    const QJsonArray& array,
    QStringList* externalPaths)
{
    QStringList paths;
    for (const QJsonValue& value : array) {
        const QString path =
            resolveLegacyPath(
                root, value, externalPaths);
        if (!path.isEmpty())
            paths.append(path);
    }
    return uniquePreservingOrder(paths);
}
}

std::unique_ptr<WorkspaceConfigurationService>
    WorkspaceConfigurationService::instance = nullptr;

WorkspaceConfigurationService::
    WorkspaceConfigurationService(
        const QString& pathOverride)
    : projectFilePathOverride(pathOverride)
{
}

WorkspaceConfigurationService*
WorkspaceConfigurationService::getInstance()
{
    if (!instance) {
        instance = std::make_unique<
            WorkspaceConfigurationService>();
    }
    return instance.get();
}

QStringList
WorkspaceConfigurationService::
    defaultFileExtensions()
{
    return SourceFiles::defaultExtensions();
}

QString WorkspaceConfigurationService::
    projectDirectoryPath(
        const QString& workspaceRoot)
{
    const QString root = normalizePath(workspaceRoot);
    return root.isEmpty()
        ? QString()
        : QDir(root).absoluteFilePath(
              QString::fromLatin1(
                  kProjectDirectory));
}

QString WorkspaceConfigurationService::
    projectFilePath(
        const QString& workspaceRoot)
{
    const QString directory =
        projectDirectoryPath(workspaceRoot);
    return directory.isEmpty()
        ? QString()
        : QDir(directory).absoluteFilePath(
              QString::fromLatin1(kProjectFile));
}

QString WorkspaceConfigurationService::
    legacyFilePath(
        const QString& workspaceRoot)
{
    const QString root = normalizePath(workspaceRoot);
    return root.isEmpty()
        ? QString()
        : QDir(root).absoluteFilePath(
              QString::fromLatin1(kLegacyFile));
}

WorkspaceConfiguration
WorkspaceConfigurationService::
    defaultConfiguration(
        const QString& workspaceRoot) const
{
    WorkspaceConfiguration configuration;
    configuration.workspaceRoot =
        normalizePath(workspaceRoot);
    if (!configuration.workspaceRoot.isEmpty()) {
        configuration.includeDirs = {
            configuration.workspaceRoot};
    }
    configuration.fileExtensions =
        defaultFileExtensions();
    return configuration;
}

WorkspaceConfigurationLoadResult
WorkspaceConfigurationService::loadWithResult(
    const QString& workspaceRoot) const
{
    WorkspaceConfigurationLoadResult result;
    result.configuration =
        defaultConfiguration(workspaceRoot);
    result.projectFilePath =
        effectiveProjectFilePath(workspaceRoot);
    result.legacyFilePath =
        legacyFilePath(workspaceRoot);
    if (!result.configuration.isValid()) {
        result.message =
            QStringLiteral(
                "No workspace is open.");
        return result;
    }

    const auto fail = [&result](WorkspaceConfigurationLoadState state, const QString& message) {
        result.state = state;
        result.loaded = false;
        result.configuration = {};
        result.message = message;
        return result;
    };
    QFile project(result.projectFilePath);
    const QFileInfo projectInfo(result.projectFilePath);
    if (projectInfo.exists() || projectInfo.isSymLink()) {
        if (!project.open(QIODevice::ReadOnly))
            return fail(WorkspaceConfigurationLoadState::ReadError,
                        QStringLiteral("Cannot read project configuration %1: %2").arg(result.projectFilePath, project.errorString()));
        const auto bytes = project.readAll();
        if (project.error() != QFileDevice::NoError)
            return fail(WorkspaceConfigurationLoadState::ReadError, project.errorString());
        const auto document = QJsonDocument::fromJson(bytes);
        const auto object = document.object();
        if (!document.isObject())
            return fail(WorkspaceConfigurationLoadState::Invalid, QStringLiteral("Project configuration is not a JSON object."));
        if (object.value("schema").toString() != QString::fromLatin1(kProjectSchema)
            || !object.value("version").isDouble() || object.value("version").toDouble() != kVersion)
            return fail(WorkspaceConfigurationLoadState::Unsupported, QStringLiteral("Project configuration schema or version is unsupported."));
        if (!validConfigurationFields(object, false))
            return fail(WorkspaceConfigurationLoadState::Invalid, QStringLiteral("Project configuration fields are invalid."));
        {
            WorkspaceConfiguration configuration;
            configuration.workspaceRoot =
                result.configuration.workspaceRoot;
            configuration.includeDirs =
                pathsFromPortableArray(
                    configuration.workspaceRoot,
                    object.value(
                        QStringLiteral(
                            "includeDirs"))
                        .toArray());
            configuration.ignoredDirs =
                pathsFromPortableArray(
                    configuration.workspaceRoot,
                    object.value(
                        QStringLiteral(
                            "ignoredDirs"))
                        .toArray());
            configuration.fileExtensions =
                object.value(
                    QStringLiteral(
                        "fileExtensions"))
                    .toVariant()
                    .toStringList();
            configuration.defines =
                definesFromObject(
                    object.value(
                        QStringLiteral("defines"))
                        .toObject());
            configuration.topModule =
                object.value(
                    QStringLiteral("topModule"))
                    .toString()
                    .trimmed();
            configuration.virtualSourceGroups =
                virtualSourceGroupsFromArray(
                    configuration.workspaceRoot,
                    object.value(
                        QStringLiteral(
                            "virtualSourceGroups"))
                        .toArray());
            result.configuration =
                normalized(configuration);
            result.configuration.storageRevision = QStringLiteral("project:")
                + QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
            result.loaded = true;
            result.state = WorkspaceConfigurationLoadState::Loaded;
            result.source =
                WorkspaceConfigurationSource::
                    ProjectFile;
            result.message =
                QStringLiteral(
                    "Portable project configuration loaded.");
            return result;
        }
    }

    QFile legacy(result.legacyFilePath);
    const QFileInfo legacyInfo(result.legacyFilePath);
    if (!legacyInfo.exists() && !legacyInfo.isSymLink()) {
        result.message = QStringLiteral("Using default workspace configuration.");
        return result;
    }
    if (!legacy.open(QIODevice::ReadOnly))
        return fail(WorkspaceConfigurationLoadState::ReadError,
                    QStringLiteral("Cannot read legacy configuration %1: %2").arg(result.legacyFilePath, legacy.errorString()));
    const auto legacyBytes = legacy.readAll();
    if (legacy.error() != QFileDevice::NoError)
        return fail(WorkspaceConfigurationLoadState::ReadError, legacy.errorString());
    const auto legacyDocument = QJsonDocument::fromJson(legacyBytes);
    const auto legacyObject = legacyDocument.object();
    if (!legacyDocument.isObject())
        return fail(WorkspaceConfigurationLoadState::Invalid, QStringLiteral("Legacy configuration is not a JSON object."));
    if (legacyObject.value("schema").toString() != QString::fromLatin1(kLegacySchema)
        || !legacyObject.value("version").isDouble() || legacyObject.value("version").toDouble() != 1)
        return fail(WorkspaceConfigurationLoadState::Unsupported, QStringLiteral("Legacy configuration schema or version is unsupported."));
    if ((legacyObject.contains("workspaceConfiguration") && !legacyObject.value("workspaceConfiguration").isObject())
        || !validConfigurationFields(legacyObject.value("workspaceConfiguration").toObject(), true))
        return fail(WorkspaceConfigurationLoadState::Invalid, QStringLiteral("Legacy configuration fields are invalid."));

    const QJsonObject object =
        legacyObject.value(
            QStringLiteral(
                "workspaceConfiguration"))
            .toObject();
    WorkspaceConfiguration configuration;
    configuration.workspaceRoot =
        result.configuration.workspaceRoot;
    configuration.includeDirs =
        pathsFromLegacyArray(
            configuration.workspaceRoot,
            object.value(
                QStringLiteral("includeDirs"))
                .toArray(),
            &result.externalPaths);
    configuration.ignoredDirs =
        pathsFromLegacyArray(
            configuration.workspaceRoot,
            object.value(
                QStringLiteral("ignoredDirs"))
                .toArray(),
            &result.externalPaths);
    configuration.fileExtensions =
        object.value(
            QStringLiteral("fileExtensions"))
            .toVariant()
            .toStringList();
    configuration.defines =
        definesFromObject(
            object.value(
                QStringLiteral("defines"))
                .toObject());
    configuration.topModule =
        object.value(
            QStringLiteral("topModule"))
            .toString()
            .trimmed();
    result.configuration =
        normalized(configuration);
    result.configuration.storageRevision = QStringLiteral("legacy:")
        + QString::fromLatin1(QCryptographicHash::hash(legacyBytes, QCryptographicHash::Sha256).toHex());
    result.loaded = true;
            result.state = WorkspaceConfigurationLoadState::Loaded;
    result.source =
        WorkspaceConfigurationSource::
            LegacySession;
    result.message =
        QStringLiteral(
            "Legacy .zs project configuration imported read-only.");
    return result;
}

WorkspaceConfiguration
WorkspaceConfigurationService::load(
    const QString& workspaceRoot) const
{
    return loadWithResult(workspaceRoot)
        .configuration;
}

bool WorkspaceConfigurationService::save(
    const WorkspaceConfiguration& configuration) const
{
    return saveWithResult(configuration).saved;
}

WorkspaceConfigurationSaveResult WorkspaceConfigurationService::saveWithResult(
    const WorkspaceConfiguration& configuration) const
{
    WorkspaceConfigurationSaveResult result;
    const auto fail = [&](const QString& message) { result.message = message; return result; };
    const WorkspaceConfiguration clean =
        normalized(configuration);
    if (!clean.isValid()) return fail(QStringLiteral("No workspace is open."));

    const QString filePath =
        effectiveProjectFilePath(
            clean.workspaceRoot);
    if (filePath.isEmpty()
        || !QDir().mkpath(
            QFileInfo(filePath)
                .absolutePath())) {
        return fail(QStringLiteral("The configuration directory could not be created."));
    }

    QLockFile lock(filePath + QStringLiteral(".write.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(1000)) return fail(QStringLiteral("Another writer is updating this workspace configuration."));
    const auto current = loadWithResult(clean.workspaceRoot);
    if (!current.usable()) return fail(current.message);
    if (clean.storageRevision.isEmpty() || current.configuration.storageRevision != clean.storageRevision) {
        result.conflict = true;
        return fail(QStringLiteral("Workspace configuration changed after this draft was loaded. Reload it before applying."));
    }

    QJsonObject object;
    object.insert(
        QStringLiteral("schema"),
        QString::fromLatin1(kProjectSchema));
    object.insert(
        QStringLiteral("version"),
        kVersion);
    object.insert(
        QStringLiteral("includeDirs"),
        relativePathArray(
            clean.workspaceRoot,
            clean.includeDirs));
    object.insert(
        QStringLiteral("ignoredDirs"),
        relativePathArray(
            clean.workspaceRoot,
            clean.ignoredDirs));
    object.insert(
        QStringLiteral("fileExtensions"),
        QJsonArray::fromStringList(
            clean.fileExtensions));
    object.insert(
        QStringLiteral("topModule"),
        clean.topModule);
    object.insert(
        QStringLiteral("defines"),
        definesObject(clean.defines));
    object.insert(
        QStringLiteral("virtualSourceGroups"),
        virtualSourceGroupsArray(
            clean.workspaceRoot,
            clean.virtualSourceGroups));

    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Indented);
    QSaveFile file(filePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) return fail(file.errorString());
    if (file.write(bytes) != bytes.size()) {
        file.cancelWriting();
        return fail(file.errorString());
    }
    // Cooperative writers share this lock. A non-cooperating external writer
    // is detected when visible at revalidation; no syscall-level CAS is claimed.
    const auto revalidated = loadWithResult(clean.workspaceRoot);
    if (!revalidated.usable() || revalidated.configuration.storageRevision != clean.storageRevision) {
        file.cancelWriting(); result.conflict = true;
        return fail(QStringLiteral("Workspace configuration changed during preparation; the draft was not written."));
    }
    if (!file.commit()) return fail(file.errorString());
    result.saved = true;
    result.revision = QStringLiteral("project:")
        + QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    result.message = QStringLiteral("Workspace configuration saved.");
    return result;
}

bool WorkspaceConfigurationService::clear(
    const QString& workspaceRoot) const
{
    const QString path =
        effectiveProjectFilePath(workspaceRoot);
    if (path.isEmpty() || !QDir().mkpath(QFileInfo(path).absolutePath())) return false;
    QLockFile lock(path + QStringLiteral(".write.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(1000)) return false;
    return !path.isEmpty()
        && (!QFileInfo(path).exists()
            || QFile::remove(path));
}

WorkspaceConfiguration
WorkspaceConfigurationService::normalized(
    const WorkspaceConfiguration& configuration) const
{
    WorkspaceConfiguration clean =
        configuration;
    clean.workspaceRoot =
        normalizePath(
            configuration.workspaceRoot);
    clean.includeDirs =
        normalizePaths(
            configuration.includeDirs);
    clean.ignoredDirs =
        normalizePaths(
            configuration.ignoredDirs);
    clean.fileExtensions =
        normalizeFileExtensions(
            configuration.fileExtensions);
    clean.defines =
        normalizeDefines(configuration.defines);
    clean.topModule =
        configuration.topModule.trimmed();
    clean.virtualSourceGroups =
        normalizeVirtualSourceGroups(
            clean.workspaceRoot,
            configuration.virtualSourceGroups);
    if (clean.includeDirs.isEmpty()
        && !clean.workspaceRoot.isEmpty()) {
        clean.includeDirs = {
            clean.workspaceRoot};
    }
    return clean;
}

QString WorkspaceConfigurationService::
    effectiveProjectFilePath(
        const QString& workspaceRoot) const
{
    if (!projectFilePathOverride.isEmpty()) {
        return normalizePath(
            projectFilePathOverride);
    }
    return projectFilePath(workspaceRoot);
}

QStringList WorkspaceConfigurationService::discoverSourceFiles(const WorkspaceConfiguration& configuration,
    QString* error, const std::function<bool()>& cancelled)
{
    error->clear();
    const auto root = QFileInfo(configuration.workspaceRoot).canonicalFilePath();
    const PathCase::Scope directoryModes;
    if (root.isEmpty() || !QFileInfo(root).isDir()) { *error = QStringLiteral("Workspace directory is unavailable."); return {}; }
    QStringList pending{configuration.workspaceRoot}, result;
    auto ignored = configuration.ignoredDirs;
    ignored << QDir(configuration.workspaceRoot).filePath(QStringLiteral(".git"));
    auto isIgnored = [&](const QString& path) {
        for (const auto& prefix : ignored) if (isInsideRoot(prefix, path)) return true;
        return false;
    };
    QSet<QString> visited;
    while (!pending.isEmpty()) {
        if (cancelled && cancelled()) { *error = QStringLiteral("Workspace source discovery cancelled."); return {}; }
        const auto path = pending.takeLast();
        if (isIgnored(path)) continue;
        const auto physical = QFileInfo(path).canonicalFilePath();
        if (!isInsideRoot(root, physical) || visited.contains(pathKey(physical))) continue;
        visited.insert(pathKey(physical));
        const QDir directory(path);
        if (!directory.exists() || !directory.isReadable()) { *error = QStringLiteral("Cannot read workspace directory: %1").arg(path); return {}; }
        for (const auto& entry : directory.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                 QDir::DirsFirst | QDir::Name | QDir::IgnoreCase)) {
            if (cancelled && cancelled()) { *error = QStringLiteral("Workspace source discovery cancelled."); return {}; }
            if (entry.isSymLink() || isIgnored(entry.absoluteFilePath()) || !isInsideRoot(root, entry.canonicalFilePath())) continue;
            if (entry.isDir()) { pending << entry.absoluteFilePath(); continue; }
            if (!entry.isFile()) continue;
            const auto suffix = QLatin1Char('.') + entry.suffix().toLower();
            for (auto extension : configuration.fileExtensions) {
                extension = extension.trimmed().toLower();
                if (!extension.startsWith('.')) extension.prepend('.');
                if (suffix == extension) { result << normalizePath(entry.absoluteFilePath()); break; }
            }
        }
    }
    result.sort(Qt::CaseInsensitive);
    result.removeDuplicates();
    return result;
}
