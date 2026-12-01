#include "uicontrols.h"
#include "uitypography.h"
#include "settingscenterpanel.h"
#include "insightvisualstyle.h"
#include "blocknotestyle.h"
#include "settingsappearancepreview.h"
#include <QAbstractSpinBox>
#include <QImageReader>
#include <QButtonGroup>
#include <QScopedValueRollback>

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDir>
#include <QFrame>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QTimer>
#include <QScrollArea>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTableView>
#include <QVBoxLayout>
#include <QStyle>
#include <QTextEdit>
#include <QFontInfo>

#include <limits>
#include <utility>

namespace {
constexpr int kCategoryIdRole = Qt::UserRole + 1;

QString workspaceDraftKey(const QString& root)
{
    if (root.trimmed().isEmpty()) return {};
    QString key = QDir::cleanPath(QFileInfo(root).absoluteFilePath());
#ifdef Q_OS_WIN
    key = key.toCaseFolded();
#endif
    return key;
}

void copySettingsLayer(SettingsCenterSnapshot& target,
                       const SettingsCenterSnapshot& source,
                       SettingsCenterScope scope)
{
    if (scope == SettingsCenterScope::Global) {
        target.globalStoragePath = source.globalStoragePath;
        target.globalRevision = source.globalRevision;
        target.globalValues = source.globalValues;
        target.globalCompatible = source.globalCompatible;
    } else {
        target.workspaceRoot = source.workspaceRoot;
        target.workspaceStoragePath = source.workspaceStoragePath;
        target.workspaceRevision = source.workspaceRevision;
        target.workspaceValues = source.workspaceValues;
        target.workspaceCompatible = source.workspaceCompatible;
        target.workspaceDocumentExists = source.workspaceDocumentExists;
    }
    target.issues.removeIf([scope](const auto& issue) { return issue.scope == scope; });
    for (const auto& issue : source.issues)
        if (issue.scope == scope) target.issues.append(issue);
    target.effectiveValues = SettingsCenterSchema::merge(target.globalValues, target.workspaceValues);
}

bool isErrorIssue(SettingsCenterIssueKind kind)
{
    return kind == SettingsCenterIssueKind::InvalidValue
        || kind == SettingsCenterIssueKind::UnsupportedDocument
        || kind == SettingsCenterIssueKind::StorageError
        || kind == SettingsCenterIssueKind::Conflict;
}


void copyValue(QVariantMap& dest, const QVariantMap& source, const QString& id)
{
    if (source.contains(id)) dest.insert(id, source.value(id));
    else dest.remove(id);
}

bool changed(const QVariantMap& a, const QVariantMap& b, const QString& id)
{
    return a.contains(id) != b.contains(id) || a.value(id) != b.value(id);
}

QList<SettingsCenterValidationIssue> fieldErrors(const QStringList& ids, const QVariantMap& values,
                                                  SettingsCenterScope scope)
{
    QVariantMap selected;
    for (const auto& id : ids) copyValue(selected, values, id);
    auto issues = SettingsCenterSchema::validateLayer(selected, scope).issues;
    issues.removeIf([](const auto& issue) { return !isErrorIssue(issue.kind); });
    const QString pinloom = QStringLiteral("integration.pinloomExecutablePath");
    const QString path = selected.value(pinloom).toString().trimmed();
    if (!path.isEmpty() && !(QFileInfo(path).isFile() && QFileInfo(path).isExecutable()))
        issues.append({scope, SettingsCenterIssueKind::InvalidValue, pinloom,
                       QObject::tr("Choose an existing executable, or clear the path for automatic discovery.")});
    const QString preset = QStringLiteral("appearance.editorBackground");
    const QString image = QStringLiteral("appearance.editorBackgroundImagePath");
    if ((ids.contains(preset) || ids.contains(image)) && values.value(preset).toString() == "Custom image"
        && !QImageReader(values.value(image).toString()).canRead())
        issues.append({scope, SettingsCenterIssueKind::InvalidValue, image, QObject::tr("Choose a readable image.")});
    return issues;
}
}

SettingsCenterPanel::SettingsCenterPanel(
    const SettingsCenterService* service,
    const QString& workspaceRoot,
    QWidget* parent)
    : QWidget(parent)
    , settingsService(service)
    , activeWorkspaceRoot(workspaceRoot)
{
    setObjectName(QStringLiteral("settingsCenterPanel"));
    setWindowFlag(Qt::WindowStaysOnTopHint, false);
    buildUi();
    updateWorkspaceScopeAvailability();
    reload();
}

SettingsCenterScope SettingsCenterPanel::scope() const
{
    return activeScope;
}

QString SettingsCenterPanel::workspaceRoot() const
{
    return activeWorkspaceRoot;
}

QString SettingsCenterPanel::currentCategoryId() const
{
    if (!categoryList || !categoryList->currentItem())
        return QString();
    return categoryList->currentItem()
        ->data(kCategoryIdRole)
        .toString();
}

SettingsCenterSnapshot SettingsCenterPanel::snapshot() const
{
    return loadedSnapshot;
}

QVariantMap SettingsCenterPanel::draftValues(
    SettingsCenterScope requestedScope) const
{
    return requestedScope == SettingsCenterScope::Global
        ? globalDraft
        : workspaceDraft;
}

QVariant SettingsCenterPanel::effectiveValue(
    const QString& fieldId) const
{
    return effectiveDraftValues().value(fieldId);
}

bool SettingsCenterPanel::hasOverride(
    const QString& fieldId,
    SettingsCenterScope requestedScope) const
{
    return (requestedScope == SettingsCenterScope::Global
                ? globalDraft
                : workspaceDraft)
        .contains(fieldId);
}

bool SettingsCenterPanel::isScopeDirty(
    SettingsCenterScope requestedScope) const
{
    return draftValues(requestedScope)
        != loadedValues(requestedScope);
}

QList<SettingsCenterValidationIssue>
SettingsCenterPanel::currentIssues() const
{
    return displayedIssues;
}

QWidget* SettingsCenterPanel::fieldEditor(
    const QString& fieldId) const
{
    const auto it = fieldBindings.constFind(fieldId);
    return it == fieldBindings.cend() ? nullptr : it->editor;
}

QString SettingsCenterPanel::categoryPageObjectName(
    const QString& categoryId)
{
    return QStringLiteral("settingsCenterCategoryPage.%1")
        .arg(categoryId);
}

QString SettingsCenterPanel::fieldEditorObjectName(
    const QString& fieldId)
{
    return QStringLiteral("settingsCenterField.%1").arg(fieldId);
}

QString SettingsCenterPanel::fieldOverrideObjectName(
    const QString& fieldId)
{
    return QStringLiteral("settingsCenterOverride.%1").arg(fieldId);
}

QString SettingsCenterPanel::fieldStateObjectName(
    const QString& fieldId)
{
    return QStringLiteral("settingsCenterFieldState.%1").arg(fieldId);
}

void SettingsCenterPanel::setWorkspaceRoot(
    const QString& workspaceRoot)
{
    if (workspaceDraftKey(activeWorkspaceRoot) == workspaceDraftKey(workspaceRoot))
        return;
    auto latest = settingsService ? settingsService->load(workspaceRoot) : SettingsCenterSnapshot{};
    latest.workspaceRoot = workspaceRoot;
    setWorkspaceSnapshot(latest);
}

void SettingsCenterPanel::setWorkspaceSnapshot(const SettingsCenterSnapshot& snapshot)
{
    const auto previousKey = workspaceDraftKey(activeWorkspaceRoot);
    const auto nextKey = workspaceDraftKey(snapshot.workspaceRoot);
    if (previousKey == nextKey) return;
    commitPendingEditors();
    if (!previousKey.isEmpty() && isScopeDirty(SettingsCenterScope::Workspace))
        workspaceDrafts.insert(previousKey, {loadedSnapshot, workspaceDraft});
    else
        workspaceDrafts.remove(previousKey);

    auto next = snapshot;
    if (isScopeDirty(SettingsCenterScope::Global))
        copySettingsLayer(next, loadedSnapshot, SettingsCenterScope::Global);
    else
        globalDraft = next.globalValues;
    if (workspaceDrafts.contains(nextKey)) {
        const auto saved = workspaceDrafts.take(nextKey);
        copySettingsLayer(next, saved.baseline, SettingsCenterScope::Workspace);
        workspaceDraft = saved.values;

    } else {
        workspaceDraft = next.workspaceValues;

    }
    loadedSnapshot = std::move(next);
    activeWorkspaceRoot = snapshot.workspaceRoot;
    if (activeWorkspaceRoot.trimmed().isEmpty()
        && activeScope == SettingsCenterScope::Workspace) {
        setScope(SettingsCenterScope::Global);
    }
    updateWorkspaceScopeAvailability();
    populateFields();
    reportIssues(loadedSnapshot.issues, tr("Workspace settings selected."),
                 !loadedSnapshot.globalCompatible || !loadedSnapshot.workspaceCompatible);
}

void SettingsCenterPanel::reload()
{


    workspaceDrafts.remove(workspaceDraftKey(activeWorkspaceRoot));
    QPointer<QWidget> previousFocus = QApplication::focusWidget();
    if (!settingsService) {
        loadedSnapshot = {};
        loadedSnapshot.workspaceRoot = activeWorkspaceRoot;
        globalDraft.clear();
        workspaceDraft.clear();
        populateFields();
        reportStatus(tr("Settings service is unavailable."), true);
        if (previousFocus)
            previousFocus->setFocus(Qt::OtherFocusReason);
        return;
    }

    loadedSnapshot = settingsService->load(activeWorkspaceRoot);
    globalDraft = loadedSnapshot.globalValues;
    workspaceDraft = loadedSnapshot.workspaceValues;
    populateFields();
    reportIssues(loadedSnapshot.issues,
                 tr("Settings loaded."),
                 !loadedSnapshot.globalCompatible
                     || !loadedSnapshot.workspaceCompatible);
    if (previousFocus)
        previousFocus->setFocus(Qt::OtherFocusReason);
}

void SettingsCenterPanel::setScope(
    SettingsCenterScope requestedScope)
{
    if (requestedScope == SettingsCenterScope::Workspace
        && activeWorkspaceRoot.trimmed().isEmpty()) {
        reportStatus(
            tr("Open a workspace to edit workspace settings."),
            true);
        const QSignalBlocker blocker(scopeCombo);
        scopeCombo->setCurrentIndex(0);
        return;
    }
    if (activeScope == requestedScope)
        return;

    commitPendingEditors();
    activeScope = requestedScope;
    const QSignalBlocker blocker(scopeCombo);
    const int index = scopeCombo->findData(
        static_cast<int>(activeScope));
    if (index >= 0)
        scopeCombo->setCurrentIndex(index);

    populateFields();
    emit scopeChanged(activeScope);
}

void SettingsCenterPanel::selectCategory(
    const QString& categoryId)
{
    if (!categoryList)
        return;
    for (int row = 0; row < categoryList->count(); ++row) {
        QListWidgetItem* item = categoryList->item(row);
        if (item
            && item->data(kCategoryIdRole).toString()
                == categoryId) {
            categoryList->setCurrentRow(row);
            return;
        }
    }
}


QString SettingsCenterPanel::activeScopeKey() const
{
    return activeScope == SettingsCenterScope::Global ? QStringLiteral("global")
        : QStringLiteral("workspace:") + workspaceDraftKey(activeWorkspaceRoot);
}

void SettingsCenterPanel::applyCurrentScope()
{
    commitPendingEditors();
    applyDraft(activeScopeKey());
}

SettingsCenterSaveResult SettingsCenterPanel::applyDraft(const QString& key)
{
    return saveFields(key, fieldBindings.keys());
}

SettingsCenterSaveResult SettingsCenterPanel::saveFields(const QString& key, const QStringList& ids)
{
    SettingsCenterSaveResult result;
    const bool global = key == "global";
    const auto scope = global ? SettingsCenterScope::Global : SettingsCenterScope::Workspace;
    const QString workspaceKey = key.mid(10);
    const bool current = global || (!workspaceKey.isEmpty() && workspaceKey == workspaceDraftKey(activeWorkspaceRoot));
    auto cached = workspaceDrafts.find(workspaceKey);
    if (!current && cached == workspaceDrafts.end()) {
        result.message = tr("The settings draft is no longer available.");
        return result;
    }
    auto& baseline = current ? loadedSnapshot : cached->baseline;
    auto& draft = global ? globalDraft : current ? workspaceDraft : cached->values;
    auto& stored = global ? baseline.globalValues : baseline.workspaceValues;
    auto& revision = global ? baseline.globalRevision : baseline.workspaceRevision;
    QVariantMap update = stored;
    QStringList dirty;
    for (const auto& id : ids) {
        if (!changed(draft, stored, id)) continue;
        dirty.append(id);
        copyValue(update, draft, id);
    }
    if (dirty.isEmpty()) { result.saved = true; return result; }
    result.issues = fieldErrors(dirty, update, scope);
    if (!result.issues.isEmpty()) {
        result.message = tr("Check the highlighted field.");
    } else if (!settingsService) {
        result.message = tr("Settings service is unavailable.");
    } else {
        result = global ? settingsService->saveGlobal(update, revision)
                        : settingsService->saveWorkspace(baseline.workspaceRoot, update, revision);
    }
    if (result.saved) {
        stored = result.normalizedValues;
        revision = result.revision;
        if (!global) baseline.workspaceDocumentExists = true;
        for (const auto& id : ids) copyValue(draft, stored, id);
        baseline.effectiveValues = SettingsCenterSchema::merge(baseline.globalValues, baseline.workspaceValues);
        if (!current && draft == stored) workspaceDrafts.erase(cached);
        if (current) populateFields();
        emit settingsApplied(scope);
    }
    reportIssues(result.issues, result.message, !result.saved);
    return result;
}

void SettingsCenterPanel::revertFields(const QStringList& ids)
{
    for (const auto& id : ids) copyValue(activeDraftValues(), loadedValues(activeScope), id);
    reportStatus({}, false);
    populateFields();
}

void SettingsCenterPanel::revertCurrentScope() { revertFields(fieldBindings.keys()); }

void SettingsCenterPanel::commitPendingEditors()
{
    for (QWidget* w = focusWidget(); w && w != this; w = w->parentWidget())
        if (auto* spin = qobject_cast<QAbstractSpinBox*>(w)) { spin->interpretText(); break; }
}

QStringList SettingsCenterPanel::unappliedScopes() const
{
    QStringList scopes;
    for (const auto& pending : pendingScopes()) scopes.append(pending.label);
    return scopes;
}

QList<SettingsCenterPanel::PendingScope> SettingsCenterPanel::pendingScopes() const
{
    QList<PendingScope> scopes;
    if (isScopeDirty(SettingsCenterScope::Global))
        scopes.append({QStringLiteral("global"), tr("Global"), activeScope == SettingsCenterScope::Global});
    if (!activeWorkspaceRoot.isEmpty()
        && isScopeDirty(SettingsCenterScope::Workspace))
        scopes.append({QStringLiteral("workspace:") + workspaceDraftKey(activeWorkspaceRoot),
            tr("Workspace: %1").arg(QDir::toNativeSeparators(activeWorkspaceRoot)),
            activeScope == SettingsCenterScope::Workspace});
    auto keys = workspaceDrafts.keys();
    keys.sort();
    for (const auto& key : keys) {
        const auto& cached = workspaceDrafts[key];
        if (cached.values != cached.baseline.workspaceValues)
            scopes.append({QStringLiteral("workspace:") + key,
                tr("Workspace: %1").arg(QDir::toNativeSeparators(cached.baseline.workspaceRoot)), false});
    }
    return scopes;
}

void SettingsCenterPanel::discardUnappliedChanges()
{
    globalDraft = loadedSnapshot.globalValues;
    workspaceDraft = loadedSnapshot.workspaceValues;
    workspaceDrafts.clear();
    populateFields();
    displayedIssues.clear();
    reportStatus(tr("Unapplied changes discarded."), false);
    emit issuesReported({});
}

void SettingsCenterPanel::updateWorkspaceScopeAvailability()
{
    if (!scopeCombo)
        return;
    const int workspaceIndex = scopeCombo->findData(
        static_cast<int>(SettingsCenterScope::Workspace));
    auto* model =
        qobject_cast<QStandardItemModel*>(scopeCombo->model());
    if (!model || workspaceIndex < 0)
        return;
    QStandardItem* item = model->item(workspaceIndex);
    if (!item)
        return;
    const bool enabled =
        !activeWorkspaceRoot.trimmed().isEmpty();
    item->setEnabled(enabled);
    item->setToolTip(
        enabled
            ? tr("Edit settings stored for the active workspace.")
            : tr("Open a workspace to enable workspace settings."));
}

void SettingsCenterPanel::applyImmediateField(
    const QString& fieldId)
{
    auto it = fieldBindings.find(fieldId);
    if (it == fieldBindings.end()
        || !settingsService
        || activeScope != SettingsCenterScope::Global) {
        return;
    }

    QVariantMap values = loadedSnapshot.globalValues;
    const QVariant requestedValue = globalDraft.value(fieldId);
    values.insert(fieldId, requestedValue);
    SettingsCenterSaveResult result =
        settingsService->saveGlobal(
            values,
            loadedSnapshot.globalRevision);
    if (!result.saved && result.conflict) {
        // Immediate fields represent one explicit user choice. If another
        // Settings Center-owned field changed concurrently, merge only this
        // choice into the latest layer and retry once with its revision.
        const QVariantMap previousLoadedValues =
            loadedSnapshot.globalValues;
        const QVariantMap previousDraftValues = globalDraft;
        SettingsCenterSnapshot latestSnapshot =
            settingsService->load(activeWorkspaceRoot);
        QVariantMap rebasedDraft =
            latestSnapshot.globalValues;
        QSet<QString> candidateFields;
        for (auto draft = previousDraftValues.cbegin();
             draft != previousDraftValues.cend();
             ++draft) {
            candidateFields.insert(draft.key());
        }
        for (auto loaded = previousLoadedValues.cbegin();
             loaded != previousLoadedValues.cend();
             ++loaded) {
            candidateFields.insert(loaded.key());
        }
        for (const QString& candidateField : candidateFields) {
            const bool loadedContains =
                previousLoadedValues.contains(candidateField);
            const bool draftContains =
                previousDraftValues.contains(candidateField);
            const bool locallyChanged =
                loadedContains != draftContains
                || (loadedContains
                    && previousLoadedValues.value(candidateField)
                           != previousDraftValues.value(candidateField));
            if (!locallyChanged)
                continue;
            if (draftContains) {
                rebasedDraft.insert(
                    candidateField,
                    previousDraftValues.value(candidateField));
            } else {
                rebasedDraft.remove(candidateField);
            }
        }
        // A global retry must not replace the workspace revision paired with
        // its existing draft. Its next Apply must still detect external edits.
        copySettingsLayer(loadedSnapshot, latestSnapshot, SettingsCenterScope::Global);
        globalDraft = std::move(rebasedDraft);
        if (loadedSnapshot.globalCompatible) {
            QVariantMap retryValues =
                loadedSnapshot.globalValues;
            retryValues.insert(fieldId, requestedValue);
            result = settingsService->saveGlobal(
                retryValues,
                loadedSnapshot.globalRevision);
        } else {
            result.saved = false;
            result.conflict = false;
            result.issues = loadedSnapshot.issues;
            result.message = tr(
                "The latest global settings are incompatible.");
        }
    }
    if (!result.saved) {
        if (loadedSnapshot.globalValues.contains(fieldId)) {
            globalDraft.insert(
                fieldId,
                loadedSnapshot.globalValues.value(fieldId));
        } else {
            globalDraft.remove(fieldId);
        }
        populateFields();
        reportIssues(
            result.issues,
            result.message.isEmpty()
                ? tr("The setting could not be saved.")
                : result.message,
            true);
        return;
    }

    loadedSnapshot.globalValues = result.normalizedValues;
    loadedSnapshot.globalRevision = result.revision;
    loadedSnapshot.effectiveValues = SettingsCenterSchema::merge(
        loadedSnapshot.globalValues,
        loadedSnapshot.workspaceValues);
    globalDraft.insert(
        fieldId,
        result.normalizedValues.value(fieldId));
    populateFields();
    reportIssues(result.issues, result.message);
    emit settingsApplied(SettingsCenterScope::Global);
}

QVariantMap SettingsCenterPanel::effectiveDraftValues() const
{
    return SettingsCenterSchema::merge(
        globalDraft, activeScope == SettingsCenterScope::Workspace ? workspaceDraft : QVariantMap());
}

QVariantMap& SettingsCenterPanel::activeDraftValues()
{
    return activeScope == SettingsCenterScope::Global
        ? globalDraft
        : workspaceDraft;
}

const QVariantMap& SettingsCenterPanel::activeDraftValues() const
{
    return activeScope == SettingsCenterScope::Global
        ? globalDraft
        : workspaceDraft;
}

const QVariantMap& SettingsCenterPanel::loadedValues(
    SettingsCenterScope requestedScope) const
{
    return requestedScope == SettingsCenterScope::Global
        ? loadedSnapshot.globalValues
        : loadedSnapshot.workspaceValues;
}


void SettingsCenterPanel::edit(const QString& id, const QVariant& value)
{
    if (populating) return;
    const auto& binding = fieldBindings[id];
    if (activeScope == SettingsCenterScope::Workspace && !binding.descriptor.workspaceAllowed) return;
    activeDraftValues().insert(id, value);
    reportStatus({}, false);
    if (binding.descriptor.immediateApply) applyImmediateField(id);
    else refreshPresentation();
}

void SettingsCenterPanel::populateFields()
{
    const QScopedValueRollback<bool> guard(populating, true);
    const auto values = effectiveDraftValues();
    for (const auto& field : std::as_const(fieldBindings))
        setEditorValue(field, values.value(field.descriptor.id));
    refreshPresentation();
}

void SettingsCenterPanel::setEditorValue(const FieldBinding& field, const QVariant& value)
{
    const QSignalBlocker guard(field.editor);
    if (field.descriptor.id == "appearance.editorBackground") {
        for (auto* button : illustrations->buttons())
            button->setChecked(button->property("preset").toString() == value.toString());
    } else if (auto* box = qobject_cast<QCheckBox*>(field.editor)) box->setChecked(value.toBool());
    else if (auto* slider = qobject_cast<QSlider*>(field.editor)) slider->setValue(value.toInt());
    else if (auto* spin = qobject_cast<QSpinBox*>(field.editor)) spin->setValue(value.toInt());
    else if (auto* real = qobject_cast<QDoubleSpinBox*>(field.editor)) real->setValue(value.toDouble());
    else if (auto* combo = qobject_cast<QComboBox*>(field.editor)) {
        if (field.descriptor.id == "blockNotes.fontFamily" && value.toString().isEmpty()) combo->setCurrentIndex(0);
        else combo->setCurrentText(value.toString());
    } else if (auto* line = qobject_cast<QLineEdit*>(field.editor)) line->setText(value.toString());
}

void SettingsCenterPanel::refreshPresentation()
{
    const bool local = activeScope == SettingsCenterScope::Workspace;
    const auto values = effectiveDraftValues();
    QStringList dirty;
    for (auto it = fieldBindings.begin(); it != fieldBindings.end(); ++it) {
        const auto& id = it.key();
        auto& f = it.value();
        const bool allowed = !local || f.descriptor.workspaceAllowed;
        f.row->setEnabled(allowed);
        if (f.inherit) f.inherit->setVisible(local && allowed && workspaceDraft.contains(id));
        if (f.percent) f.percent->setText(tr("%1%").arg(values.value(id).toInt()));
        if (changed(activeDraftValues(), loadedValues(activeScope), id)) dirty.append(id);
        if (f.error) { f.error->clear(); f.error->hide(); }
    }
    displayedIssues = fieldErrors(dirty, values, activeScope);
    for (const auto& issue : std::as_const(displayedIssues)) {
        if (auto* error = fieldBindings.value(issue.fieldId).error) {
            error->setText(issue.message);
            error->show();
        }
    }
    for (auto it = sections.begin(); it != sections.end(); ++it) {
        if (!it->actions) continue;
        bool pending = false, invalid = false;
        for (const auto& id : it->ids) pending |= dirty.contains(id);
        for (const auto& issue : std::as_const(displayedIssues)) invalid |= it->ids.contains(issue.fieldId);
        it->actions->setVisible(pending);
        it->apply->setEnabled(pending && !invalid);
    }
    const bool custom = values.value("appearance.editorBackground") == "Custom image";
    imageFileRow->setVisible(custom);
    const QString path = values.value("appearance.editorBackgroundImagePath").toString();
    imageFileName->setText(QFileInfo(path).fileName());
    imageFileName->setToolTip(QDir::toNativeSeparators(path));
    tintSample->setTint(values.value("appearance.floatingContextOpacity").toInt());
    backgroundPreview->setOptions(values);
    const auto appearance = BlockNoteStyle::resolve(values);
    BlockNoteStyle::format(blockPreview->document(), appearance);
    blockPreview->setStyleSheet(QStringLiteral("QTextEdit {background:%1;color:%2;border:1px solid %3;border-radius:6px;padding:8px;}")
        .arg(appearance.background.name(QColor::HexArgb), appearance.text.name(), appearance.border.name(QColor::HexArgb)));
    blockFontResult->setText(tr("%1 · %2 px · %3×").arg(QFontInfo(appearance.font).family())
                             .arg(appearance.font.pixelSize()).arg(appearance.lineHeight));
    blockFontReset->setEnabled(!local);
}

void SettingsCenterPanel::reportIssues(const QList<SettingsCenterValidationIssue>& issues,
                                      const QString& message, bool failed)
{
    QStringList errors;
    for (const auto& issue : issues) {
        if (!isErrorIssue(issue.kind) || issue.fieldId == SettingsCenterSchema::legacyShortcuts().id) continue;
        if (issue.scope == activeScope && std::none_of(displayedIssues.cbegin(), displayedIssues.cend(),
                [&](const auto& shown) { return shown.kind == issue.kind && shown.fieldId == issue.fieldId; }))
            displayedIssues.append(issue);
        auto* field = fieldBindings.value(issue.fieldId).error;
        if (field && issue.scope == activeScope) { field->setText(issue.message); field->show(); }
        else errors.append(issue.message);
    }
    if (failed && errors.isEmpty() && issues.isEmpty()) errors.append(message);
    reportStatus(errors.join('\n'), !errors.isEmpty());
    if (!errors.isEmpty()) emit issuesReported(errors);
}

void SettingsCenterPanel::reportStatus(const QString& message, bool error)
{
    statusLabel->setText(error ? message : QString());
    statusLabel->setVisible(error && !message.isEmpty());
    statusLabel->setProperty("hasError", error);
    statusLabel->setProperty("settingsCenterError", error);
    emit statusChanged(message, error);
}
