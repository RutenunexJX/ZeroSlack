#pragma once
#include <QHash>
#include <QList>
#include <QStringList>
#include <functional>

namespace FsmProcedure {
struct Guard {
    QString expression;
    bool positive = true;
    QString selector;
    QStringList values;
    bool caseItem = false;
    bool unresolved = false;
    bool alternative = false;
    QList<Guard> operands;
};
struct Write {
    QString target;
    QString value;
    QList<Guard> guards;
    int process = 0;
    int line = 0;
    int column = 0;
    bool clocked = false;
};
struct Model {
    QList<Write> writes;
    QHash<QPair<int,QString>, bool> resetLevels;
};
Model read(const QString& source, const QString& module, const std::function<bool()>& cancel);
QString negated(const QString& expression);
QString conjunction(const QStringList& terms);
}
