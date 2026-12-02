#include "activitylogservice.h"

#include <QMutexLocker>
#include <numeric>

namespace {
constexpr int kMaxActivityLogEvents = 2000;
}

ActivityLogService::ActivityLogService(QObject* parent)
    : QObject(parent)
{
    qRegisterMetaType<ActivityLogEvent>("ActivityLogEvent");
}

ActivityLogService* ActivityLogService::getInstance()
{
    static ActivityLogService service;
    return &service;
}

void ActivityLogService::append(const QString& source,
                                ActivityLogLevel level,
                                const QString& message,
                                int durationMs,
                                const QString& correlationId,
                                bool requiresAttention)
{
    if (message.trimmed().isEmpty())
        return;
    ActivityLogEvent event;
    event.timestamp = QDateTime::currentDateTime();
    event.source = source;
    event.level = level;
    event.message = message;
    event.durationMs = durationMs;
    event.correlationId = correlationId;
    event.requiresAttention = requiresAttention
        || level == ActivityLogLevel::Warning || level == ActivityLogLevel::Error;

    bool unreadUpdated;
    {
        QMutexLocker locker(&mutex);
        const auto previous = unreadByLevel;
        event.sequence = nextSequence++;
        eventList.append(event);
        if (event.requiresAttention)
            ++unreadByLevel[static_cast<size_t>(event.level)];
        if (eventList.size() > kMaxActivityLogEvents) {
            const auto& oldest = eventList.constFirst();
            if (oldest.requiresAttention && oldest.sequence > readThrough)
                --unreadByLevel[static_cast<size_t>(oldest.level)];
            eventList.removeFirst();
        }
        unreadUpdated = previous != unreadByLevel;
    }

    emit eventAppended(event);
    if (unreadUpdated)
        emit unreadChanged();
}

int ActivityLogService::unreadCount() const
{
    QMutexLocker locker(&mutex);
    return std::accumulate(unreadByLevel.begin(), unreadByLevel.end(), 0);
}

void ActivityLogService::markReadThrough(quint64 sequence)
{
    bool unreadUpdated;
    {
        QMutexLocker locker(&mutex);
        const quint64 bounded = qMin(sequence, nextSequence - 1);
        if (bounded <= readThrough)
            return;
        const auto previous = unreadByLevel;
        if (bounded == nextSequence - 1) {
            unreadByLevel.fill(0);
        } else if (!eventList.isEmpty()) {
            const quint64 first = eventList.constFirst().sequence;
            for (auto seq = qMax(first, readThrough + 1); seq <= bounded; ++seq) {
                const auto& event = eventList.at(qsizetype(seq - first));
                if (event.requiresAttention)
                    --unreadByLevel[static_cast<size_t>(event.level)];
            }
        }
        readThrough = bounded;
        unreadUpdated = previous != unreadByLevel;
    }
    if (unreadUpdated)
        emit unreadChanged();
}

ActivityLogLevel ActivityLogService::unreadLevel() const
{
    QMutexLocker locker(&mutex);
    if (unreadByLevel[static_cast<size_t>(ActivityLogLevel::Error)] > 0)
        return ActivityLogLevel::Error;
    if (unreadByLevel[static_cast<size_t>(ActivityLogLevel::Warning)] > 0)
        return ActivityLogLevel::Warning;
    return ActivityLogLevel::Info;
}

void ActivityLogService::clear()
{
    QMutexLocker locker(&mutex);
    const bool unreadUpdated = std::accumulate(unreadByLevel.begin(), unreadByLevel.end(), 0) > 0;
    unreadByLevel.fill(0);
    eventList.clear();
    readThrough = nextSequence - 1;
    locker.unlock();
    emit cleared();
    if (unreadUpdated)
        emit unreadChanged();
}

QList<ActivityLogEvent> ActivityLogService::events() const
{
    QMutexLocker locker(&mutex);
    return eventList;
}

QList<ActivityLogEvent> ActivityLogService::eventsAfter(quint64 sequence) const
{
    QMutexLocker locker(&mutex);
    if (eventList.isEmpty() || sequence >= eventList.constLast().sequence)
        return {};
    const auto first = eventList.constFirst().sequence;
    if (sequence < first)
        return eventList;
    return eventList.sliced(qsizetype(sequence - first + 1));
}

QString ActivityLogService::levelDisplayName(ActivityLogLevel level)
{
    switch (level) {
    case ActivityLogLevel::Trace:
        return QStringLiteral("Trace");
    case ActivityLogLevel::Info:
        return QStringLiteral("Info");
    case ActivityLogLevel::Warning:
        return QStringLiteral("Warning");
    case ActivityLogLevel::Error:
        return QStringLiteral("Error");
    }
    return QStringLiteral("Info");
}

QString ActivityLogService::formatEvent(const ActivityLogEvent& event)
{
    QString line = QStringLiteral("[%1] [%2] [%3] %4")
                       .arg(event.timestamp.time().toString(QStringLiteral("HH:mm:ss.zzz")),
                            event.source,
                            levelDisplayName(event.level),
                            event.message);
    if (event.durationMs >= 0)
        line += QStringLiteral(" (%1 ms)").arg(event.durationMs);
    if (!event.correlationId.isEmpty())
        line += QStringLiteral(" #%1").arg(event.correlationId);
    return line;
}
