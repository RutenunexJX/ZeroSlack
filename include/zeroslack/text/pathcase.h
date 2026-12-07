#pragma once

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <optional>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace PathCase {

#ifdef Q_OS_WIN
inline std::optional<bool> directoryMode(const QString& path)
{
    QString native = QDir::toNativeSeparators(path);
    if (!native.startsWith(u"\\\\?\\") && !native.startsWith(u"\\\\.\\"))
        native = native.startsWith(u"\\\\") ? QStringLiteral("\\\\?\\UNC\\") + native.mid(2)
                                         : QStringLiteral("\\\\?\\") + native;
    const HANDLE handle = CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return std::nullopt;
    // The Win32 FileCaseSensitiveInfo class is 23. Older MinGW SDK target
    // macros omit two earlier enum entries, shifting their symbolic ordinal.
    ULONG flags = 0;
    const bool read = GetFileInformationByHandleEx(handle, static_cast<FILE_INFO_BY_HANDLE_CLASS>(23),
                                                    &flags, sizeof(flags));
    CloseHandle(handle);
    return read ? std::optional<bool>((flags & 1u) != 0) : std::nullopt;
}
#endif

// Cache directory observations only for the current synchronous traversal.
// A new capture can immediately observe a replaced directory or changed flag.
class DirectoryModes {
public:
    using Probe = std::optional<bool> (*)(const QString&);
    explicit DirectoryModes(Probe probe) : probe(probe) {}

    QString key(const QString& absolute)
    {
        if (absolute.isEmpty()) return {};
        const auto known = paths.constFind(absolute);
        if (known != paths.cend()) return known.value();
        if (absolute == absolute.toCaseFolded()) return absolute;
        qsizetype start = 0;
        if (absolute.startsWith(u"//")) {
            const auto server = absolute.indexOf('/', 2);
            const auto share = server < 0 ? -1 : absolute.indexOf('/', server + 1);
            start = share < 0 ? absolute.size() : share + 1;
        } else {
            const auto slash = absolute.indexOf('/');
            start = slash < 0 ? absolute.size() : slash + 1;
        }
        QString result = absolute.left(start).toCaseFolded();
        while (start < absolute.size()) {
            const auto slash = absolute.indexOf('/', start);
            const auto end = slash < 0 ? absolute.size() : slash;
            const auto name = absolute.mid(start, end - start);
            const auto folded = name.toCaseFolded();
            const auto parentEnd = start >= 2 && absolute.at(start - 2) == ':' ? start : start - 1;
            result += name != folded && sensitive(absolute.left(qMax<qsizetype>(1, parentEnd))) ? name : folded;
            if (slash < 0) break;
            result += '/';
            start = slash + 1;
        }
        paths.insert(absolute, result);
        return result;
    }

private:
    bool sensitive(const QString& directory)
    {
        const auto it = modes.constFind(directory);
        if (it != modes.cend()) return it.value();
        const auto observed = probe(directory);
        bool value = observed.value_or(false);
        if (!observed) {
            const auto parent = QFileInfo(directory).absolutePath();
            if (parent != directory && !parent.isEmpty())
                value = sensitive(parent);
        }
        modes.insert(directory, value);
        return value;
    }
    Probe probe;
    QHash<QString, bool> modes;
    QHash<QString, QString> paths;
};

class Scope {
public:
#ifdef Q_OS_WIN
    Scope() : modes(directoryMode), previous(current) { if (!current) current = &modes; }
    ~Scope() { current = previous; }
    static QString key(const QString& absolute)
    {
        if (current) return current->key(absolute);
        DirectoryModes local(directoryMode);
        return local.key(absolute);
    }
private:
    DirectoryModes modes;
    DirectoryModes* previous;
    inline static thread_local DirectoryModes* current = nullptr;
#else
    static QString key(const QString& absolute) { return absolute; }
#endif
    Q_DISABLE_COPY_MOVE(Scope)
#ifndef Q_OS_WIN
public:
    Scope() = default;
#endif
};
} // namespace PathCase
