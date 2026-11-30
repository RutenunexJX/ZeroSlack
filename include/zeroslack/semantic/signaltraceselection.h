#pragma once
#include <QString>

struct SignalTraceSelection {
    QString fileName;
    QString name;
    bool isValid() const { return !fileName.isEmpty() && !name.isEmpty(); }
    bool operator==(const SignalTraceSelection&) const = default;
};
