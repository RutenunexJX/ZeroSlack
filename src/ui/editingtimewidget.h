#pragma once

#include "zeroslackexport.h"
#include <QPointer>
#include <QWidget>

class EditingTimeService;
class QLabel;
class QTimer;

class ZEROSLACK_API EditingTimeWidget final : public QWidget {
public:
    explicit EditingTimeWidget(EditingTimeService* service, QWidget* parent = nullptr);

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void refresh();

    QPointer<EditingTimeService> service;
    QLabel* label;
    QTimer* refreshTimer;
};
