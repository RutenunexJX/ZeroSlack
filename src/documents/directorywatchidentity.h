#pragma once

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHash>
#include <QSet>
#include <functional>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <sys/stat.h>
#endif

// Qt can keep a valid handle to a renamed directory, while listing its old
// spelling. Observe the containing directory and compare filesystem identities.
class DirectoryWatchIdentity {
public:
    explicit DirectoryWatchIdentity(QFileSystemWatcher& files, std::function<void(const QString&)> replaced)
        : onReplacement(std::move(replaced))
    {
        const auto probe = [this](const QString& path) { check(path); };
        QObject::connect(&files, &QFileSystemWatcher::directoryChanged, &anchors, probe);
        QObject::connect(&anchors, &QFileSystemWatcher::directoryChanged, &anchors, probe);
    }

    void setDirectories(const QSet<QString>& paths, bool sampleNew = true)
    {
        QSet<QString> desired;
        QSet<QString> anchorPaths;
        for (const auto& path : paths) {
            const auto id = key(path);
            desired.insert(id);
            if (!entries.contains(id)) {
                const QString parent = key(QFileInfo(path).absolutePath());
                entries.insert(id, {path, parent, sampleNew ? generation(path) : QByteArray(), sampleNew});
                children.insert(parent, id);
            }
        }
        for (auto it = entries.begin(); it != entries.end();) {
            if (!desired.contains(it.key())) {
                children.remove(it->parent, it.key());
                it = entries.erase(it);
            } else {
                if (!desired.contains(it->parent)) anchorPaths.insert(QFileInfo(it->path).absolutePath());
                ++it;
            }
        }
        const auto watched = anchors.directories();
        for (const auto& path : watched)
            if (!anchorPaths.remove(path)) anchors.removePath(path);
        if (!anchorPaths.isEmpty()) anchors.addPaths(anchorPaths.values());
    }

    void registered(const QString& path)
    {
        auto it = entries.find(key(path));
        if (it != entries.end() && !it->sampled) {
            it->generation = generation(path);
            it->sampled = true;
        }
    }

    static bool contains(const QString& root, const QString& path)
    {
        const auto directory = key(root), candidate = key(path);
        return candidate == directory || candidate.startsWith(directory.endsWith('/') ? directory : directory + '/');
    }

private:
    struct Entry { QString path, parent; QByteArray generation; bool sampled; };
    QFileSystemWatcher anchors;
    QHash<QString, Entry> entries;
    QMultiHash<QString, QString> children;
    std::function<void(const QString&)> onReplacement;

    static QString key(const QString& path)
    {
        const auto cleaned = QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
        return cleaned.toCaseFolded();
#else
        return cleaned;
#endif
    }

    static QByteArray generation(const QString& path)
    {
#ifdef Q_OS_WIN
        const auto native = QDir::toNativeSeparators(path).toStdWString();
        HANDLE handle = CreateFileW(native.c_str(), FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle == INVALID_HANDLE_VALUE) return {};
        BY_HANDLE_FILE_INFORMATION info{};
        const bool read = GetFileInformationByHandle(handle, &info);
        CloseHandle(handle);
        if (!read) return {};
        const quint64 volume = info.dwVolumeSerialNumber;
        const quint64 index = (quint64(info.nFileIndexHigh) << 32) | info.nFileIndexLow;
#else
        struct stat info{};
        if (::stat(QFile::encodeName(path).constData(), &info) != 0) return {};
        const quint64 volume = info.st_dev, index = info.st_ino;
#endif
        return QByteArray::number(volume) + '/' + QByteArray::number(index);
    }

    void check(const QString& path)
    {
        const auto parent = key(path);
        auto candidates = children.values(parent);
        if (entries.contains(parent) && !candidates.contains(parent)) candidates.append(parent);
        QStringList replaced;
        for (const auto& candidate : candidates) {
            auto it = entries.find(candidate);
            if (it == entries.end() || !it->sampled) continue;
            const auto current = generation(it->path);
            if (current != it->generation) {
                it->generation = current;
                replaced.append(it->path);
            }
        }
        for (const auto& item : replaced) onReplacement(item);
    }
};
