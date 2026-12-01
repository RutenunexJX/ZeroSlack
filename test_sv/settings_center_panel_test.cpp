#include "settingscenterpanel.h"
#include "testuistyle.h"

#include <QSlider>
#include <QTabBar>
#include <QTableView>
#include <QTest>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>

#include <iostream>

namespace {
int checks = 0;
int failures = 0;

void check(bool condition, const char* message)
{
    ++checks;
    if (condition)
        return;
    ++failures;
    std::cerr << "FAIL: " << message << '\n';
}

bool writeBytes(const QString& path, const QByteArray& bytes)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        return false;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(bytes) == bytes.size();
}

QByteArray readBytes(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

QByteArray workspaceDocument(const QJsonObject& values,
                             int externalGeneration = 0)
{
    QJsonObject root{
        {QStringLiteral("schema"),
         QStringLiteral("ZeroSlack.SettingsCenter")},
        {QStringLiteral("version"), 1},
        {QStringLiteral("values"), values},
    };
    if (externalGeneration > 0) {
        root.insert(QStringLiteral("externalGeneration"),
                    externalGeneration);
    }
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool hasIssue(
    const QList<SettingsCenterValidationIssue>& issues,
    SettingsCenterIssueKind kind)
{
    for (const SettingsCenterValidationIssue& issue : issues) {
        if (issue.kind == kind)
            return true;
    }
    return false;
}
}

int main(int argc, char* argv[])
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
    QApplication app(argc, argv);
    if (!initializeUiStyleForTest()) return 2;

    QTemporaryDir temporary;
    check(temporary.isValid(), "temporary directory is valid");
    if (!temporary.isValid())
        return 1;

    const QString globalPath =
        QDir(temporary.path()).absoluteFilePath(
            QStringLiteral("global.ini"));
    const QString workspaceRoot =
        QDir(temporary.path()).absoluteFilePath(
            QStringLiteral("workspace"));
    const QString workspacePath =
        QDir(temporary.path()).absoluteFilePath(
            QStringLiteral("workspace-settings.json"));
    check(QDir().mkpath(workspaceRoot),
          "workspace fixture exists");

    {
        QSettings global(globalPath, QSettings::IniFormat);
        global.setValue(
            QStringLiteral("editorAppearance/fontFamily"),
            QStringLiteral("Iosevka"));
        global.setValue(
            QStringLiteral("editorAppearance/fontSizePt"),
            14);
        global.setValue(
            QStringLiteral("settingsCenter/shortcut/overrides"),
            QVariantMap{
                {QStringLiteral("file.save"),
                 QStringLiteral("Ctrl+S")},
            });
        global.sync();
    }
    check(writeBytes(
              workspacePath,
              workspaceDocument(
                  QJsonObject{
                      {QStringLiteral("font.sizePt"), 20},
                  })),
          "workspace fixture is written");

    SettingsCenterService service(globalPath, workspacePath);
    SettingsCenterPanel panel(&service, workspaceRoot);
    panel.resize(900, 680);
    panel.show();
    QApplication::processEvents();

    auto* pages = panel.findChild<QListWidget*>("settingsCenterCategoryList");
    auto* tabs = panel.findChild<QTabBar*>("settingsEditorSections");
    auto* size = qobject_cast<QSpinBox*>(panel.fieldEditor("font.sizePt"));
    auto* family = qobject_cast<QLineEdit*>(panel.fieldEditor("font.family"));
    auto* theme = qobject_cast<QComboBox*>(panel.fieldEditor("appearance.theme"));
    auto* tint = qobject_cast<QSlider*>(panel.fieldEditor("appearance.floatingContextOpacity"));
    auto* opacity = qobject_cast<QSlider*>(panel.fieldEditor("appearance.editorBackgroundOpacity"));
    auto* pin = qobject_cast<QLineEdit*>(panel.fieldEditor("integration.pinloomExecutablePath"));
    const auto button = [&](const QString& name) {return panel.findChild<QPushButton*>(name);};
    const auto saveImage = [&](QString name) {
        const auto path = qEnvironmentVariable("ZEROSLACK_SETTINGS_EVIDENCE");
        QApplication::processEvents();
        if (!path.isEmpty()) check(panel.grab().save(path + '/' + name + ".png"), "save actual settings screenshot");
    };
    check(pages && pages->count()==3 && tabs && tabs->count()==4, "three real pages and four editor sections");
    check(!panel.fieldEditor("shortcut.overrides") && !panel.findChild<QTableView*>(), "no shortcut editor");
    for (const auto& cat : SettingsCenterSchema::categories())
        for (const auto& field : cat.fields) check(panel.fieldEditor(field.id), "all editable settings have a control");
    check(size && family && theme && tint && opacity && pin, "settings controls exist");
    if (!size || !family || !theme || !tint || !opacity || !pin) return 1;
    const auto preview = panel.findChild<QWidget*>("settingsEditorBackgroundPreview");
    check(preview && theme->isEnabled() && size->value()==14, "Global reads its own stored values");
    QTest::qWait(80);
    saveImage("appearance-default");
    const auto initial = preview->grab().toImage();
    button("settingsIllustration.Peekaboo")->click();
    opacity->setValue(78);
    saveImage("appearance-modified");
    check(initial != preview->grab().toImage() && button("settingsCenterApply.background")->isVisible()
          && service.load().value("appearance.editorBackgroundOpacity")==55, "draft changes actual image preview only");
    button("settingsCenterRevert.background")->click();
    saveImage("appearance-reverted");
    check(initial == preview->grab().toImage() && !button("settingsCenterApply.background")->isVisible(),
          "revert restores the exact original picture and hides section actions");
    panel.resize(520,650);
    saveImage("appearance-narrow");
    for (auto* option : panel.findChildren<QPushButton*>()) {
        if (option->property("preset").isValid())
            check(panel.rect().contains(QRect(option->mapTo(&panel,QPoint()),option->size())), "every illustration fits the narrow panel");
    }
    panel.resize(900,680);
    panel.selectCategory("editor");
    size->setValue(19);
    saveImage("editor-code");
    panel.selectCategory("appearance");
    theme->setCurrentText("Dark");
    tint->setValue(76);
    check(service.load().value("appearance.theme")=="Dark" && service.load().value("appearance.floatingContextOpacity")==76
          && service.load().globalValues.value("font.sizePt")==14, "immediate controls persist individually while draft stays pending");
    button("settingsIllustration.Balancing")->click();
    button("settingsCenterApply.background")->click();
    panel.selectCategory("general");
    pin->setText(temporary.filePath("missing.exe"));
    auto* pinError = panel.findChild<QLabel*>(SettingsCenterPanel::fieldStateObjectName("integration.pinloomExecutablePath"));
    check(pinError && pinError->isVisible() && !button("settingsCenterApply.pinloom")->isEnabled(),
          "invalid executable shows a local error and disables its section");
    saveImage("general-invalid");
    auto* restore = qobject_cast<QCheckBox*>(panel.fieldEditor("layout.restoreWorkspaceSession"));
    restore->toggle();
    button("settingsCenterApply.session")->click();
    check(!service.load().value("layout.restoreWorkspaceSession").toBool() && !service.load().globalValues.contains("integration.pinloomExecutablePath"),
          "invalid path does not block another section or get saved with it");
    button("settingsCenterRevert.pinloom")->click();
    saveImage("general");
    panel.selectCategory("editor");
    button("settingsCenterApply.code")->click();
    check(service.load().globalValues.value("font.sizePt")==19, "returning to Code preserves its draft");
    tabs->setCurrentIndex(1);
    saveImage("editor-block-notes");
    tabs->setCurrentIndex(0);
    panel.setScope(SettingsCenterScope::Workspace);
    auto* inherit = button(SettingsCenterPanel::fieldOverrideObjectName("font.family"));
    check(size->value()==20 && family->isEnabled() && family->text()=="Iosevka" && !inherit->isVisible()
          && !pin->isEnabled() && !theme->isEnabled(), "Workspace shows inherited and overridden values with original field scopes");
    family->setFocus();
    family->setText("Consolas");
    check(inherit->isVisible(), "editing an inherited value creates an inline override");
    button("settingsCenterApply.code")->click();
    check(service.load(workspaceRoot).workspaceValues.value("font.family")=="Consolas", "workspace override persists");
    inherit->click();
    button("settingsCenterApply.code")->click();
    check(!service.load(workspaceRoot).hasWorkspaceOverride("font.family") && family->text()=="Iosevka",
          "inline restoration resumes inheritance after reopening");
    size->setValue(22);
    const auto previousFocus = QApplication::focusWidget();
    const int topLevels = QApplication::topLevelWidgets().size();
    check(writeBytes(workspacePath, workspaceDocument({{"font.sizePt",25}}, 2)), "external workspace edit");
    const auto external = readBytes(workspacePath);
    panel.applyCurrentScope();
    check(hasIssue(panel.currentIssues(), SettingsCenterIssueKind::Conflict) && readBytes(workspacePath)==external
          && panel.isScopeDirty(SettingsCenterScope::Workspace) && previousFocus==QApplication::focusWidget()
          && QApplication::topLevelWidgets().size()==topLevels, "conflict keeps draft, external changes, view and focus");
    SettingsCenterPanel reopened(&service, workspaceRoot);
    check(reopened.effectiveValue("font.sizePt")==19 && reopened.effectiveValue("appearance.editorBackground")=="Balancing"
          && !reopened.isScopeDirty(SettingsCenterScope::Global), "saved settings reopen cleanly");
    check(!(panel.windowFlags() & Qt::WindowStaysOnTopHint), "settings do not request always on top");

    // Real two-layer revisions: an immediate global retry must leave the
    // workspace draft paired with W0 even when the disk has advanced to W1.
    {
        const QString a = temporary.filePath("draft-a");
        const QString b = temporary.filePath("draft-b");
        QDir().mkpath(a); QDir().mkpath(b);
        SettingsCenterService isolated(temporary.filePath("draft-global.ini"));
        check(isolated.saveGlobal({{"font.sizePt", 14}}).saved
                  && isolated.saveWorkspace(a, {{"font.sizePt", 20}}).saved,
              "draft fixtures are persisted through the settings owner");
        SettingsCenterPanel drafts(&isolated, a);
        auto* font = qobject_cast<QSpinBox*>(drafts.fieldEditor("font.sizePt"));
        auto* theme = qobject_cast<QComboBox*>(drafts.fieldEditor("appearance.theme"));
        check(font && theme, "draft editors are available");
        if (font && theme) {
            const auto original = drafts.snapshot();
            drafts.setScope(SettingsCenterScope::Workspace); font->setValue(21);
            drafts.setScope(SettingsCenterScope::Global); font->setValue(18);
            check(isolated.saveWorkspace(a, {{"font.sizePt", 25}}, original.workspaceRevision).saved
                      && isolated.saveGlobal({{"font.sizePt", 19}}, original.globalRevision).saved,
                  "external W1 and G1 are committed");
            theme->setCurrentText("Dark");
            check(drafts.snapshot().workspaceRevision == original.workspaceRevision
                      && drafts.snapshot().workspaceValues.value("font.sizePt").toInt() == 20
                      && drafts.draftValues(SettingsCenterScope::Workspace).value("font.sizePt").toInt() == 21
                      && drafts.draftValues(SettingsCenterScope::Global).value("font.sizePt").toInt() == 18
                      && isolated.load(a).globalValues.value("appearance.theme").toString() == "Dark",
                  "global immediate retry preserves the complete W0 baseline and both drafts");
            drafts.setScope(SettingsCenterScope::Workspace); drafts.applyCurrentScope();
            check(hasIssue(drafts.currentIssues(), SettingsCenterIssueKind::Conflict)
                      && isolated.load(a).workspaceValues.value("font.sizePt").toInt() == 25,
                  "workspace Apply rejects stale W0 after global retry without overwriting W1");
            drafts.setWorkspaceRoot(b);
            check(drafts.draftValues(SettingsCenterScope::Global).value("font.sizePt").toInt() == 18
                      && !drafts.isScopeDirty(SettingsCenterScope::Workspace),
                  "workspace switch preserves global draft and starts a separate workspace draft");
            font->setValue(23);
            drafts.setWorkspaceRoot(a);
            check(font->value() == 21 && drafts.snapshot().workspaceRevision == original.workspaceRevision,
                  "returning to A restores its failed-save draft and original revision together");
            drafts.setWorkspaceRoot({});
            drafts.setWorkspaceRoot(b); drafts.setScope(SettingsCenterScope::Workspace);
            check(font->value() == 23, "workspace drafts survive closing and reopening the selected workspace");
            drafts.applyCurrentScope();
            check(isolated.load(b).workspaceValues.value("font.sizePt").toInt() == 23
                      && drafts.isScopeDirty(SettingsCenterScope::Global),
                  "B applies independently while the global draft remains unapplied");
            drafts.reload();
            check(!drafts.isScopeDirty(SettingsCenterScope::Global), "explicit reload discards the selected global draft");
            drafts.setWorkspaceRoot(a);
            check(drafts.draftValues(SettingsCenterScope::Workspace).value("font.sizePt").toInt() == 21,
                  "explicit reload of B does not discard A's draft");
        }
    }

    {
        const QString a = temporary.filePath("discard-a");
        const QString b = temporary.filePath("discard-b");
        QDir().mkpath(a); QDir().mkpath(b);
        SettingsCenterService isolated(temporary.filePath("discard-global.ini"));
        check(isolated.saveGlobal({{"font.sizePt", 14}}).saved
                  && isolated.saveWorkspace(a, {{"font.sizePt", 20}}).saved
                  && isolated.saveWorkspace(b, {{"font.sizePt", 22}}).saved,
              "all-scope discard baselines are persisted");
        SettingsCenterPanel drafts(&isolated, a);
        auto* font = qobject_cast<QSpinBox*>(drafts.fieldEditor("font.sizePt"));
        auto* theme = qobject_cast<QComboBox*>(drafts.fieldEditor("appearance.theme"));
        drafts.setScope(SettingsCenterScope::Workspace); font->setValue(21);
        drafts.setWorkspaceRoot(b); font->setValue(23);
        drafts.setScope(SettingsCenterScope::Global); font->setValue(18);
        theme->setCurrentText("Dark");
        drafts.setWorkspaceRoot({});
        check(drafts.unappliedScopes().size() == 3,
              "query includes Global and both cached workspaces after closing the workspace");
        const auto before = isolated.load(a);
        drafts.discardUnappliedChanges();
        check(drafts.unappliedScopes().isEmpty()
                  && isolated.load(a).globalRevision == before.globalRevision
                  && isolated.load(a).workspaceRevision == before.workspaceRevision
                  && isolated.load(a).globalValues.value("appearance.theme").toString() == "Dark",
              "discard writes nothing and retains a successfully applied immediate field");
        drafts.setWorkspaceRoot(a); drafts.setScope(SettingsCenterScope::Workspace);
        check(font->value() == 20, "A's discarded cache does not reappear");
        drafts.setWorkspaceRoot(b);
        check(font->value() == 22, "B's discarded cache does not reappear");
    }
    {
        const QString path = temporary.filePath("immediate-failure.ini");
        SettingsCenterService isolated(path);
        check(isolated.saveGlobal({{"appearance.theme", "Light"}}).saved, "write-failure baseline is saved");
        SettingsCenterPanel failure(&isolated);
        int applied = 0;
        QObject::connect(&failure, &SettingsCenterPanel::settingsApplied,
                         &failure, [&](SettingsCenterScope) { ++applied; });
        check(QFile::rename(path, path + ".before") && QDir().mkpath(path),
              "isolated global destination becomes an unwritable file target");
        auto* theme = qobject_cast<QComboBox*>(failure.fieldEditor("appearance.theme"));
        theme->setCurrentText("Dark");
        auto* status = failure.findChild<QLabel*>("settingsCenterStatusLabel");
        check(theme->currentText() == "Light" && status
                  && status->property("settingsCenterError").toBool()
                  && !status->text().isEmpty() && applied == 0
                  && !failure.isScopeDirty(SettingsCenterScope::Global),
              "failed immediate save restores the field and reports failure");
        failure.discardUnappliedChanges();
        check(QFileInfo(path).isDir(), "discard does not attempt to persist a failed immediate value");
    }

    std::cout << "settings_center_panel_test: "
              << (checks - failures) << '/' << checks
              << " checks passed\n";
    return failures == 0 ? 0 : 1;
}
