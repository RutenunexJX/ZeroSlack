#pragma once
#include "simulationcommandplanner.h"
#include "uidialogs.h"
#include "usertemplateservice.h"
#include "zeroslackexport.h"
#include <functional>
class QListWidget;
class QComboBox;
class QPlainTextEdit;
class QTableWidget;
class QCheckBox;
class QPushButton;

class ZEROSLACK_API TemplateManagerDialog final : public UiDialog
{
    Q_OBJECT
  public:
    TemplateManagerDialog(UserTemplateService *service, const SimulationCommandRequest &request,
                          const QString &workspace, QWidget *parent = nullptr);
  private:
    void reload();
    void load(int row);
    void save();
    void remove();
    void resetOverride();
    void selectBundled(const QString& id);
    void inspect(const std::function<void(const QList<SemanticSymbolRecord> &)> &done);
    void bindCallable();
    void createImplementation();
    void editRoles();
    void configureInput(int row);
    void addInput(const QString &name, const QVariantMap &input = {});
    QVariantMap inputs() const;
    void status(const QString &text);
    UserTemplateService *service;
    SimulationCommandRequest request;
    QString workspace;
    QList<UserTemplateRecord> records;
    UserTemplateRecord selected;
    quint64 revision = 0;
    quint64 operation = 0;
    QListWidget *list;
    QLineEdit *name, *description, *symbol, *aliases, *extensions;
    QCheckBox* acceptsBody;
    QComboBox *scope, *kind, *level, *location;
    QPlainTextEdit *body, *packages;
    QTableWidget *inputTable, *fieldTable;
    QLineEdit *tag, *eventMessage, *condition;
    QCheckBox *messageInput;
    QLabel *notice;
    QPushButton *erase, *restore;
};
