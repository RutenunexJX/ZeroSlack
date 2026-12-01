#pragma once

#include <QString>

class QMainWindow;

namespace ZeroSlack {
int runDeskGridSession(QMainWindow& window, const QString& endpoint, const QString& workspace,
                       const QString& locator);
int reportDeskGridStartupError(const QString& endpoint, const QString& message);
}
