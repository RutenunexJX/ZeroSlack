#ifndef SETTINGSCENTERPANEL_H
#define SETTINGSCENTERPANEL_H

#include "zeroslackexport.h"

#include "settingscenterservice.h"

#include <QHash>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>
#include <QWidget>

class QButtonGroup;
class QGridLayout;
class QTabBar;
class QVBoxLayout;
class SettingsAppearancePreview;
class SettingsTintSample;
class QBoxLayout;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QStandardItemModel;
class QTextEdit;

Q_DECLARE_METATYPE(SettingsCenterScope)

class ZEROSLACK_API SettingsCenterPanel : public QWidget
{
    Q_OBJECT

public:
    explicit SettingsCenterPanel(
        const SettingsCenterService* service,
        const QString& workspaceRoot = QString(),
        QWidget* parent = nullptr);

    SettingsCenterScope scope() const;
    QString workspaceRoot() const;
    QString currentCategoryId() const;
    SettingsCenterSnapshot snapshot() const;
    QVariantMap draftValues(SettingsCenterScope scope) const;
    QVariant effectiveValue(const QString& fieldId) const;
    bool hasOverride(const QString& fieldId,
                     SettingsCenterScope scope) const;
    bool isScopeDirty(SettingsCenterScope scope) const;
    void commitPendingEditors();
    QStringList unappliedScopes() const;
    struct PendingScope {
        QString key;
        QString label;
        bool current = false;
    };
    QList<PendingScope> pendingScopes() const;
    SettingsCenterSaveResult applyDraft(const QString& key);
    void discardUnappliedChanges();
    QList<SettingsCenterValidationIssue> currentIssues() const;

    QWidget* fieldEditor(const QString& fieldId) const;

    static QString categoryPageObjectName(
        const QString& categoryId);
    static QString fieldEditorObjectName(const QString& fieldId);
    static QString fieldOverrideObjectName(const QString& fieldId);
    static QString fieldStateObjectName(const QString& fieldId);

public slots:
    void setWorkspaceRoot(const QString& workspaceRoot);
    void setWorkspaceSnapshot(const SettingsCenterSnapshot& snapshot);
    void reload();
    void setScope(SettingsCenterScope scope);
    void selectCategory(const QString& categoryId);
    void applyCurrentScope();
    void revertCurrentScope();

signals:
    void scopeChanged(SettingsCenterScope scope);
    void statusChanged(const QString& message, bool hasError);
    void issuesReported(const QStringList& messages);
    void settingsApplied(SettingsCenterScope scope);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    struct FieldBinding {
        SettingsCenterFieldDescriptor descriptor;
        QWidget* editor = nullptr;
        QLabel* error = nullptr;
        QPushButton* inherit = nullptr;
        QLabel* percent = nullptr;
        QWidget* row = nullptr;
    };
    struct Section {
        QStringList ids;
        QVBoxLayout* layout = nullptr;
        QWidget* actions = nullptr;
        QPushButton* apply = nullptr;
    };
    struct WorkspaceDraft { SettingsCenterSnapshot baseline; QVariantMap values; };
    void buildUi();
    void updateResponsiveLayout();
    void updateWorkspaceScopeAvailability();
    void refreshStyle();
    void populateFields();
    void refreshPresentation();
    void setEditorValue(const FieldBinding& binding, const QVariant& value);
    void edit(const QString& id, const QVariant& value);
    void createSection(const QString& key, QWidget* page, QVBoxLayout* layout, const QString& title = {});
    void finishSection(const QString& key);
    void addField(const QString& key, const QString& id);
    void addIllustrations(const QString& key);
    void chooseImage();
    void revertFields(const QStringList& ids);
    SettingsCenterSaveResult saveFields(const QString& scopeKey, const QStringList& ids);
    void applyImmediateField(const QString& id);
    void reportIssues(const QList<SettingsCenterValidationIssue>& issues, const QString& message, bool failed = false);
    void reportStatus(const QString& message, bool error);
    QString activeScopeKey() const;
    QVariantMap effectiveDraftValues() const;
    QVariantMap& activeDraftValues();
    const QVariantMap& activeDraftValues() const;
    const QVariantMap& loadedValues(SettingsCenterScope scope) const;
    const SettingsCenterService* settingsService = nullptr;
    QString activeWorkspaceRoot;
    SettingsCenterScope activeScope = SettingsCenterScope::Global;
    SettingsCenterSnapshot loadedSnapshot;
    QVariantMap globalDraft, workspaceDraft;
    QHash<QString, WorkspaceDraft> workspaceDrafts;
    QList<SettingsCenterValidationIssue> displayedIssues;
    QHash<QString, FieldBinding> fieldBindings;
    QHash<QString, Section> sections;
    QComboBox* scopeCombo = nullptr;
    QListWidget* categoryList = nullptr;
    QStackedWidget* categoryStack = nullptr;
    QBoxLayout* rootBox = nullptr;
    QWidget* navigation = nullptr;
    QLabel* statusLabel = nullptr;
    QTabBar* editorTabs = nullptr;
    QGridLayout* illustrationLayout = nullptr;
    QButtonGroup* illustrations = nullptr;
    QWidget* imageFileRow = nullptr;
    QLabel* imageFileName = nullptr;
    SettingsAppearancePreview* backgroundPreview = nullptr;
    SettingsTintSample* tintSample = nullptr;
    QTextEdit* blockPreview = nullptr;
    QLabel* blockFontResult = nullptr;
    QPushButton* blockFontReset = nullptr;
    bool populating = false;
};

#endif // SETTINGSCENTERPANEL_H
