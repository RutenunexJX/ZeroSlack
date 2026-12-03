#ifndef USERTEMPLATESERVICE_H
#define USERTEMPLATESERVICE_H

#include "completiontypes.h"

#include <QList>
#include <QString>
#include <QJsonObject>
#include <memory>
#include <functional>

struct UserTemplateRecord {
    QString id;
    QString commandToken;
    QString label;
    QString description;
    QString insertText;
    int selectionStart = -1;
    int selectionLength = 0;
    CodeTemplateSlotList templateSlots;
    QVariantMap command;
    QString storageSource;
    QVariantMap extraFields;
    QString bundledId;
    bool bundledStateOnly = false;
    QString definitionSource;
};

struct UserTemplateIssue {
    QString source;
    QString id;
    QString field;
    QString reason;
};

struct UserTemplateLoadReport {
    bool valid = false;
    QList<UserTemplateRecord> records;
    QList<UserTemplateIssue> issues;
    QString failureReason;
};

using UserTemplateSaveReport = UserTemplateLoadReport;

class UserTemplateService
{
public:
    static UserTemplateService* getInstance();

    explicit UserTemplateService(
        const QString& globalTemplateFilePath = QString(),
        const QString& workspaceTemplateFilePath = QString());
    ~UserTemplateService();

    QString storageLocation() const;
    QString globalTemplateLocation() const;
    QString workspaceTemplateLocation() const;
    QString bundledTemplateLocation() const;
    void setBundledTemplateFilePath(const QString& filePath);
    void setGlobalTemplateFilePath(const QString& filePath);
    void setWorkspaceRoot(const QString& workspaceRoot);
    void setWorkspaceTemplateFilePath(const QString& filePath);
    UserTemplateLoadReport reload() const;
    UserTemplateLoadReport loadReport() const;
    QList<UserTemplateRecord> records() const;
    QList<UserTemplateRecord> recordsForFile(const QString& fileName, bool simulationOnly = false) const;
    QList<CodeTemplateItem> catalogForFile(const QString& fileName, bool simulationOnly = false) const;
    UserTemplateSaveReport saveRecord(const UserTemplateRecord& record, bool workspace, quint64 expectedRevision = 0, const QString& expectedStorageRevision = {}) const;
    UserTemplateSaveReport deleteRecord(const QString& id, bool workspace, quint64 expectedRevision = 0, const QString& expectedStorageRevision = {}) const;
    UserTemplateSaveReport setBundledHidden(const UserTemplateRecord& record, bool hidden, bool workspace,
        const QString& file = {}, quint64 expectedRevision = 0) const;
    UserTemplateSaveReport resetBundledOverride(const UserTemplateRecord& record, bool workspace,
        const QString& file = {}, quint64 expectedRevision = 0) const;
    QString storageRevision(bool workspace) const;
    static QJsonObject toJson(const UserTemplateRecord& record);
    static UserTemplateLoadReport fromJson(const QJsonObject& object);
    static QList<UserTemplateRecord> simulationBuiltins();
    QVariantMap signalRoles() const;
    QString setSignalRoles(const QVariantMap& roles) const;
    QList<CodeTemplateItem> catalog() const;
    quint64 catalogRevision() const;
    quint64 fileReadsForTesting() const { return fileReads; }
    QList<CodeTemplateItem> matchingTemplates(
        const QString& commandToken) const;
    CodeTemplateItem templateForCommand(const QString& commandToken) const;

    UserTemplateSaveReport validateRecords(
        const QList<UserTemplateRecord>& records) const;
    UserTemplateSaveReport setRecords(
        const QList<UserTemplateRecord>& records) const;
    UserTemplateSaveReport addOrUpdateRecord(
        const UserTemplateRecord& record) const;
    bool removeRecord(const QString& id) const;
    void clear() const;

private:
    struct SourceVersions {
        QString bundled;
        QString global;
        QString workspace;
        bool operator==(const SourceVersions&) const = default;
    };
    struct CachedLayer {
        QString version;
        QList<UserTemplateRecord> records;
    };
    QString globalTemplateFilePath;
    QString workspaceTemplateFilePath;
    QString bundledTemplateFilePath;
    mutable SourceVersions cachedVersions;
    mutable UserTemplateLoadReport cachedReport;
    mutable UserTemplateLoadReport lastLoadReport;
    mutable CachedLayer bundledLayer, globalLayer, workspaceLayer;
    mutable QList<CodeTemplateItem> cachedCatalog;
    mutable bool cacheValid = false;
    mutable quint64 revision = 0;
    mutable quint64 fileReads = 0;
    void ensureLoaded() const;
    void resetScopeCache();
    SourceVersions sourceVersions() const;
    UserTemplateLoadReport loadCatalog(const SourceVersions& before, bool forceRead) const;
    UserTemplateSaveReport updateRecords(bool workspace, quint64 expectedRevision,
        const QString& expectedStorageRevision,
        const std::function<void(QList<UserTemplateRecord>&)>& update) const;

    static std::unique_ptr<UserTemplateService> instance;
};

#endif // USERTEMPLATESERVICE_H
