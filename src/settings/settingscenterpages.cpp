#include "settingscenterpanel.h"

#include "blocknotestyle.h"
#include "pinloomhostclient.h"
#include "settingsappearancepreview.h"
#include "uicontrols.h"
#include "uitypography.h"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QResizeEvent>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabBar>
#include <QTextEdit>
#include <QVBoxLayout>

namespace {
QLabel* label(const QString& text, QWidget* parent, UiTypography::Role role = UiTypography::Role::Body)
{
    auto* result = new QLabel(text, parent);
    UiTypography::apply(result, role);
    return result;
}

QPushButton* action(const QString& text, const QString& name, QWidget* parent)
{
    auto* button = UiControls::pushButton(text, parent);
    button->setObjectName(name);
    button->setAutoDefault(false);
    UiTypography::apply(button, UiTypography::Role::Body);
    return button;
}

QVBoxLayout* column(QWidget* widget, int gap = 6)
{
    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(gap);
    return layout;
}

QLabel* errorLabel(const QString& id, QWidget* parent)
{
    auto* error = label({}, parent);
    error->setObjectName(SettingsCenterPanel::fieldStateObjectName(id));
    error->setProperty("fieldError", true);
    error->setWordWrap(true);
    error->hide();
    return error;
}
}

void SettingsCenterPanel::buildUi()
{
    UiTypography::apply(this, UiTypography::Role::Body);
    rootBox = new QBoxLayout(QBoxLayout::LeftToRight, this);
    rootBox->setSizeConstraint(QLayout::SetNoConstraint);
    rootBox->setContentsMargins(12, 10, 12, 4);
    rootBox->setSpacing(12);
    navigation = new QWidget(this);
    navigation->setObjectName("settingsCenterNavigationSurface");
    auto* nav = column(navigation, 9);
    nav->setContentsMargins(9, 12, 9, 9);
    scopeCombo = UiControls::comboBox(navigation);
    scopeCombo->setObjectName("settingsCenterScopeCombo");
    scopeCombo->setAccessibleName(tr("Settings scope"));
    scopeCombo->addItem(tr("Global"), int(SettingsCenterScope::Global));
    scopeCombo->addItem(tr("Workspace"), int(SettingsCenterScope::Workspace));
    nav->addWidget(scopeCombo);
    categoryList = UiControls::listWidget(navigation);
    categoryList->setObjectName("settingsCenterCategoryList");
    categoryList->setAccessibleName(tr("Settings pages"));
    categoryList->setSpacing(1);
    categoryList->setFrameShape(QFrame::NoFrame);
    categoryList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    categoryList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    nav->addWidget(categoryList, 1);
    rootBox->addWidget(navigation);

    auto* content = new QWidget(this);
    content->setObjectName("settingsCenterContentSurface");
    content->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* contentLayout = column(content);
    contentLayout->setContentsMargins(18, 12, 18, 12);
    categoryStack = new QStackedWidget(content);
    categoryStack->setObjectName("settingsCenterCategoryStack");
    contentLayout->addWidget(categoryStack, 1);
    statusLabel = errorLabel("storage", content);
    statusLabel->setObjectName("settingsCenterStatusLabel");
    contentLayout->addWidget(statusLabel);
    rootBox->addWidget(content, 1);

    for (const auto& category : SettingsCenterSchema::categories()) {
        auto* item = new QListWidgetItem(category.title, categoryList);
        item->setData(Qt::UserRole + 1, category.id);
        item->setFont(UiTypography::font());
        item->setSizeHint(QSize(100, 32));
        auto* page = new QWidget(categoryStack);
        page->setObjectName(categoryPageObjectName(category.id));
        auto* layout = column(page, 12);
        layout->addWidget(label(category.title, page, UiTypography::Role::PageTitle));
        categoryStack->addWidget(page);

        if (category.category == SettingsCenterCategory::Appearance) {
            createSection("window", page, layout);
            addField("window", "appearance.theme");
            addField("window", "appearance.floatingContextOpacity");
            auto* rule = new QFrame(page);
            rule->setFrameShape(QFrame::HLine);
            rule->setObjectName("settingsBackgroundRule");
            layout->addWidget(rule);
            createSection("background", page, layout, tr("Editor background"));
            addIllustrations("background");
            addField("background", "appearance.editorBackgroundOpacity");
            finishSection("background");
        } else if (category.category == SettingsCenterCategory::Editor) {
            editorTabs = new QTabBar(page);
            editorTabs->setObjectName("settingsEditorSections");
            editorTabs->setExpanding(false);
            editorTabs->setDrawBase(false);
            editorTabs->setUsesScrollButtons(true);
            layout->addWidget(editorTabs);
            auto* stack = new QStackedWidget(page);
            layout->addWidget(stack);
            for (const auto& part : QList<QPair<QString,QString>>{
                    {"code", tr("Code")}, {"blocks", tr("Block notes")}, {"annotations", tr("Annotations")},
                    {"analysis", tr("Analysis")}}) {
                const QString& key = part.first;
                editorTabs->addTab(part.second);
                auto* tab = new QWidget(stack);
                stack->addWidget(tab);
                auto* inner = column(tab);
                createSection(key, tab, inner);
                QStringList ids;
                if (key == "code") ids = {"font.family","font.sizePt","font.lineHeight","font.ligaturesEnabled"};
                if (key == "blocks") ids = {"blockNotes.style","blockNotes.background","blockNotes.textColor",
                    "blockNotes.borderColor","blockNotes.fontFamily","blockNotes.sizePx","blockNotes.lineHeight"};
                if (key == "annotations") ids = {"annotation.enabled","annotation.maxPerLine","annotation.maxLanes"};
                if (key == "analysis") ids = {"analysis.enabled","analysis.incremental","analysis.maxDiagnostics"};
                for (const auto& id : ids) addField(key, id);
                if (key == "blocks") {
                    auto* row = new QHBoxLayout;
                    blockFontResult = label({}, tab);
                    blockFontResult->setObjectName("settingsBlockFontResult");
                    row->addWidget(blockFontResult, 1);
                    blockFontReset = action(tr("Reset font"), "settingsResetBlockFont", tab);
                    row->addWidget(blockFontReset);
                    sections[key].layout->addLayout(row);
                    blockPreview = new QTextEdit(tab);
                    blockPreview->setObjectName("settingsBlockNotesPreview");
                    blockPreview->setReadOnly(true);
                    blockPreview->setFixedHeight(66);
                    blockPreview->setPlainText(tr("Design note\nSynchronize the receive path before sampling."));
                    sections[key].layout->addWidget(blockPreview);
                    connect(blockFontReset, &QPushButton::clicked, this, [this] {
                        for (const auto* id : {"blockNotes.fontFamily","blockNotes.sizePx","blockNotes.lineHeight"})
                            activeDraftValues().remove(id);
                        populateFields();
                    });
                }
                finishSection(key);
                inner->addStretch();
            }
            connect(editorTabs, &QTabBar::currentChanged, stack, &QStackedWidget::setCurrentIndex);
        } else {
            createSection("session", page, layout, tr("Workspace session"));
            addField("session", "layout.restoreWorkspaceSession");
            addField("session", "layout.rememberPanelState");
            finishSection("session");
            createSection("pinloom", page, layout, tr("Pinloom"));
            addField("pinloom", "integration.pinloomExecutablePath");
            finishSection("pinloom");
        }
        layout->addStretch();
    }
    connect(scopeCombo, &QComboBox::currentIndexChanged, this, [this](int i) {
        setScope(static_cast<SettingsCenterScope>(scopeCombo->itemData(i).toInt()));
    });
    connect(categoryList, &QListWidget::currentRowChanged, categoryStack, &QStackedWidget::setCurrentIndex);
    categoryList->setCurrentRow(0);
    connect(&ApplicationThemeManager::instance(), &ApplicationThemeManager::themeChanged, this, [this] {
        refreshStyle();
        refreshPresentation();
    });
    refreshStyle();
    updateResponsiveLayout();
}

void SettingsCenterPanel::createSection(const QString& key, QWidget* page, QVBoxLayout* layout, const QString& title)
{
    auto* area = new QWidget(page);
    area->setObjectName("settingsSection." + key);
    auto& section = sections[key];
    section.layout = column(area, 6);
    if (!title.isEmpty()) section.layout->addWidget(label(title, area, UiTypography::Role::PanelTitle));
    layout->addWidget(area);
}

void SettingsCenterPanel::finishSection(const QString& key)
{
    auto& section = sections[key];
    section.actions = new QWidget(section.layout->parentWidget());
    auto* layout = new QHBoxLayout(section.actions);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->addStretch();
    auto* revert = action(tr("Revert"), "settingsCenterRevert." + key, section.actions);
    section.apply = action(tr("Apply"), "settingsCenterApply." + key, section.actions);
    section.apply->setProperty("primaryAction", true);
    layout->addWidget(revert);
    layout->addWidget(section.apply);
    section.layout->addWidget(section.actions);
    section.actions->hide();
    connect(revert, &QPushButton::clicked, this, [this,key] { revertFields(sections[key].ids); });
    connect(section.apply, &QPushButton::clicked, this, [this,key] {
        commitPendingEditors();
        saveFields(activeScopeKey(), sections[key].ids);
    });
}

void SettingsCenterPanel::addField(const QString& key, const QString& id)
{
    auto& section = sections[key];
    section.ids.append(id);
    auto& f = fieldBindings[id];
    f.descriptor = *SettingsCenterSchema::field(id);
    const auto& d = f.descriptor;
    auto* owner = section.layout->parentWidget();
    f.row = new QWidget(owner);
    auto* row = new QHBoxLayout(f.row);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);
    auto* title = label(d.title, f.row);
    title->setWordWrap(true);
    title->setProperty("settingsFieldLabel", true);
    title->setFixedWidth(150);
    title->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    row->addWidget(title, 2);
    if (d.valueKind == SettingsCenterValueKind::Boolean) {
        auto* box = UiControls::checkBox(f.row);
        f.editor = box;
        connect(box, &QCheckBox::toggled, this, [this,id](bool checked) { edit(id, checked); });
    } else if (d.useSlider) {
        auto* slider = UiControls::slider(Qt::Horizontal, f.row);
        slider->setRange(d.minimumValue.toInt(), d.maximumValue.toInt());
        slider->setMaximumWidth(245);
        f.editor = slider;
        connect(slider, &QSlider::valueChanged, this, [this,id](int value) { edit(id, value); });
    } else if (d.valueKind == SettingsCenterValueKind::Integer) {
        auto* spin = UiControls::spinBox(f.row);
        spin->setRange(d.minimumValue.toInt(), d.maximumValue.toInt());
        spin->setMaximumWidth(140);
        f.editor = spin;
        connect(spin, &QSpinBox::valueChanged, this, [this,id](int value) { edit(id, value); });
    } else if (d.valueKind == SettingsCenterValueKind::Real) {
        auto* spin = UiControls::doubleSpinBox(f.row);
        spin->setDecimals(2);
        spin->setRange(d.minimumValue.toDouble(), d.maximumValue.toDouble());
        spin->setSingleStep(.05);
        spin->setMaximumWidth(140);
        f.editor = spin;
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this,id](double value) { edit(id, value); });
    } else if (!d.choices.isEmpty() || id == "blockNotes.fontFamily") {
        auto* combo = UiControls::comboBox(f.row);
        combo->setMaximumWidth(245);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(6);
        if (id == "blockNotes.fontFamily") {
            combo->setEditable(true);
            combo->addItem(tr("UI default"));
            combo->addItems(QFontDatabase::families());
        } else combo->addItems(d.choices);
        f.editor = combo;
        connect(combo, &QComboBox::currentTextChanged, this, [this,id,combo](const QString& text) {
            edit(id, id == "blockNotes.fontFamily" && text == combo->itemText(0) ? QString() : text);
        });
    } else {
        auto* line = UiControls::lineEdit(f.row);
        line->setMinimumWidth(44);
        line->setMaximumWidth(id == "integration.pinloomExecutablePath" ? 480 : 245);
        if (id == "integration.pinloomExecutablePath") {
            line->setPlaceholderText(tr("Automatic discovery"));
            line->setClearButtonEnabled(true);
            line->setToolTip(QDir::toNativeSeparators(PinloomHostClient::discoverExecutablePath()));
        } else if (id.startsWith("blockNotes.")) line->setPlaceholderText(tr("Theme color"));
        f.editor = line;
        connect(line, &QLineEdit::textChanged, this, [this,id](const QString& value) { edit(id, value); });
    }
    title->setBuddy(f.editor);
    f.editor->setObjectName(fieldEditorObjectName(id));
    f.editor->setAccessibleName(d.title);
    f.editor->setToolTip(d.description);
    UiTypography::apply(f.editor, UiTypography::Role::Body);
    row->addWidget(f.editor, 3);
    if (d.useSlider) {
        f.percent = label({}, f.row);
        f.percent->setMinimumWidth(f.percent->fontMetrics().horizontalAdvance("100%"));
        f.percent->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        row->addWidget(f.percent);
        if (id == "appearance.floatingContextOpacity") {
            tintSample = new SettingsTintSample(f.row);
            row->addWidget(tintSample);
        }
    }
    if (id == "integration.pinloomExecutablePath") {
        auto* browse = action(tr("Browse…"), "settingsCenterFilePathBrowse." + id, f.row);
        row->addWidget(browse);
        connect(browse, &QPushButton::clicked, this, [this,id] {
            auto* line = qobject_cast<QLineEdit*>(fieldEditor(id));
            const auto file = QFileDialog::getOpenFileName(this, tr("Select Pinloom"), line->text(), tr("Executables (*.exe);;All files (*)"));
            if (!file.isEmpty()) line->setText(file);
        });
    }
    row->addStretch(1);
    if (d.workspaceAllowed) {
        f.inherit = action(tr("Use global"), fieldOverrideObjectName(id), f.row);
        f.inherit->setAccessibleName(tr("Use global value for %1").arg(d.title));
        row->addWidget(f.inherit);
        connect(f.inherit, &QPushButton::clicked, this, [this,id] { workspaceDraft.remove(id); populateFields(); });
    }
    f.error = errorLabel(id, owner);
    section.layout->addWidget(f.row);
    section.layout->addWidget(f.error);
}

void SettingsCenterPanel::addIllustrations(const QString& key)
{
    const QString presetId = "appearance.editorBackground", pathId = "appearance.editorBackgroundImagePath";
    auto& section = sections[key];
    section.ids << presetId << pathId;
    auto* owner = section.layout->parentWidget();
    auto* choices = new QWidget(owner);
    choices->setObjectName(fieldEditorObjectName(presetId));
    choices->setAccessibleName(tr("Editor background"));
    auto& preset = fieldBindings[presetId];
    preset.descriptor = *SettingsCenterSchema::field(presetId);
    preset.editor = preset.row = choices;
    illustrationLayout = new QGridLayout(choices);
    illustrationLayout->setContentsMargins(0,0,0,0);
    illustrationLayout->setSpacing(4);
    illustrationLayout->setAlignment(Qt::AlignLeft);
    illustrations = new QButtonGroup(choices);
    for (const auto& name : preset.descriptor.choices) {
        const bool custom = name == "Custom image";
        auto* button = new QPushButton(custom ? tr("+  Custom…") : name, choices);
        button->setAutoDefault(false);
        button->setCheckable(true);
        button->setProperty("preset", name);
        button->setObjectName("settingsIllustration." + name);
        if (name != "None" && !custom) {
            const QPixmap image(":/backgrounds/" + name.toLower() + ".png");
            if (!image.isNull()) {
                const QRect crop(image.width()/2, image.height()/2, image.width()-image.width()/2, image.height()-image.height()/2);
                button->setIcon(QIcon(image.copy(crop).scaled(34, 25, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
                button->setIconSize(QSize(34, 25));
            }
        }
        illustrations->addButton(button, illustrations->buttons().size());
        illustrationLayout->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this,presetId,name,custom] {
            const auto path = effectiveValue("appearance.editorBackgroundImagePath").toString();
            if (custom && (path.isEmpty() || !QImageReader(path).canRead()))
                chooseImage();
            else edit(presetId, name);
        });
    }
    section.layout->addWidget(choices);
    imageFileRow = new QWidget(owner);
    auto* file = new QHBoxLayout(imageFileRow);
    file->setContentsMargins(0,0,0,0);
    imageFileName = label({}, imageFileRow);
    imageFileName->setTextInteractionFlags(Qt::TextSelectableByKeyboard);
    imageFileName->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    file->addWidget(imageFileName, 1);
    auto* change = action(tr("Change image…"), "settingsChangeBackgroundImage", imageFileRow);
    file->addWidget(change);
    connect(change, &QPushButton::clicked, this, &SettingsCenterPanel::chooseImage);
    auto& path = fieldBindings[pathId];
    path.descriptor = *SettingsCenterSchema::field(pathId);
    path.editor = change;
    path.row = imageFileRow;
    path.error = errorLabel(pathId, owner);
    section.layout->addWidget(imageFileRow);
    section.layout->addWidget(path.error);
    backgroundPreview = new SettingsAppearancePreview(owner);
    section.layout->addWidget(backgroundPreview);
}

void SettingsCenterPanel::chooseImage()
{
    const auto file = QFileDialog::getOpenFileName(this, tr("Editor background"),
        effectiveValue("appearance.editorBackgroundImagePath").toString(), tr("Images (*.png *.jpg *.jpeg *.bmp *.webp);;All files (*)"));
    if (!file.isEmpty() && QImageReader(file).canRead()) {
        activeDraftValues().insert("appearance.editorBackgroundImagePath", file);
        activeDraftValues().insert("appearance.editorBackground", "Custom image");
    }
    populateFields();
    if (!file.isEmpty() && !QImageReader(file).canRead()) {
        auto* error = fieldBindings["appearance.editorBackgroundImagePath"].error;
        error->setText(tr("This file could not be read as an image."));
        error->show();
    }
}

void SettingsCenterPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateResponsiveLayout();
}

void SettingsCenterPanel::updateResponsiveLayout()
{
    if (!illustrationLayout) return;
    const bool narrow = width() < 680;
    for (auto* title : findChildren<QLabel*>())
        if (title->property("settingsFieldLabel").toBool()) title->setFixedWidth(width() < 445 ? 96 : narrow ? 126 : 150);
    rootBox->setDirection(narrow ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    navigation->setMinimumWidth(narrow ? 0 : 144);
    navigation->setMaximumWidth(narrow ? QWIDGETSIZE_MAX : 144);
    categoryList->setFlow(narrow ? QListView::LeftToRight : QListView::TopToBottom);
    categoryList->setWrapping(false);
    categoryList->setMaximumHeight(narrow ? 37 : QWIDGETSIZE_MAX);
    navigation->setMaximumHeight(narrow ? 103 : QWIDGETSIZE_MAX);
    const int columns = qBound(1, (width() - (narrow ? 72 : 236)) / 111, 5);
    for (int i = 0; i < illustrations->buttons().size(); ++i) {
        auto* button = illustrations->button(i);
        if (illustrationLayout->itemAtPosition(i / columns, i % columns)
            && illustrationLayout->itemAtPosition(i / columns, i % columns)->widget() == button) continue;
        illustrationLayout->addWidget(button, i / columns, i % columns);
    }
}

void SettingsCenterPanel::refreshStyle()
{
    const auto& t = InsightVisualStyle::theme();
    const auto wash = [](int paper, int ink) { return (paper * 91 + ink * 9) / 100; };
    const QColor selection(wash(t.surface.panel.red(), t.accent.red()), wash(t.surface.panel.green(), t.accent.green()),
                           wash(t.surface.panel.blue(), t.accent.blue()));
    setStyleSheet(QStringLiteral(
        "QWidget#settingsCenterNavigationSurface {background:%1;border-radius:7px;}"
        "QWidget#settingsCenterContentSurface {background:%2;border-radius:7px;}"
        "QListWidget#settingsCenterCategoryList {background:transparent;border:0;outline:0;}"
        "QListWidget#settingsCenterCategoryList::item {padding:3px 5px;border-radius:4px;}"
        "QListWidget#settingsCenterCategoryList::item:selected {background:%3;color:%4;}"
        "QLabel {color:%4;} QLabel[fieldError=true] {color:%5;}"
        "QPushButton[primaryAction=true]:enabled {background:%7;color:white;border-radius:5px;padding:5px 15px;}"
        "QFrame#settingsBackgroundRule {color:%6;max-height:1px;}"
        "QPushButton[preset] {color:%4;background:transparent;border:1px solid transparent;padding:3px 5px;border-radius:5px;min-height:26px;}"
        "QPushButton[preset]:hover {background:%1;} QPushButton[preset]:checked {border:1px solid %7;background:%3;}"
        "QPushButton[preset]:focus {border:2px solid %7;}"
        "QTabBar::tab {padding:6px 9px;color:%8;background:transparent;border-bottom:2px solid transparent;}"
        "QTabBar::tab:selected {color:%4;border-bottom-color:%7;}").arg(t.panelSubtle.name(), t.surface.panel.name(),
            selection.name(), t.textPrimary.name(), t.statusBar.errorText.name(), t.border.name(), t.accent.name(), t.textSecondary.name()));
    for (auto* widget : findChildren<QWidget*>()) {
        if (qobject_cast<QLabel*>(widget) && widget->property("uiTextRole").isValid()) continue;
        if (qobject_cast<QAbstractButton*>(widget) || qobject_cast<QAbstractSpinBox*>(widget) ||
            qobject_cast<QComboBox*>(widget) || qobject_cast<QLineEdit*>(widget) || qobject_cast<QTabBar*>(widget))
            UiTypography::apply(widget, UiTypography::Role::Body);
    }
}
