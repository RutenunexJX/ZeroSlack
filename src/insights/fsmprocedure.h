#pragma once
#include <zeroslack/semantic/semanticsourcerange.h>
#include <QHash>
#include <QList>
#include <QStringList>
#include <functional>
#include <memory>
#include <optional>

namespace slang::ast { class Compilation; class DefinitionSymbol; }

namespace FsmProcedure {
enum class Comparison { None, Equal, NotEqual, CaseEqual, CaseNotEqual, WildEqual, WildNotEqual };
struct Guard {
    QString expression;
    bool positive = true;
    QString selector;
    QStringList values;
    bool caseItem = false;
    bool unresolved = false;
    bool alternative = false;
    QList<Guard> operands;
    Comparison comparison = Comparison::None;
    bool logicalNot = false;
};
struct Write {
    QString target;
    QString value;
    QList<Guard> guards;
    int process = 0;
    SemanticSourceRange source;
    bool clocked = false;
};
struct Model {
    QList<Write> writes;
    QHash<QPair<int,QString>, bool> resetLevels;
    bool requiresElaboration = false;
    QList<QList<int>> excludedProcesses;
    QHash<QString,int> instanceConfigurations;
};
QHash<const slang::ast::DefinitionSymbol*,std::shared_ptr<const Model>>
collect(slang::ast::Compilation& compilation, const std::function<bool()>& cancelled);
std::optional<Model> forInstance(const Model& model, const QString& instancePath);
QString negated(const QString& expression);
QString conjunction(const QStringList& terms);
}
