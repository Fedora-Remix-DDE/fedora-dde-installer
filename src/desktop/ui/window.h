#pragma once

#include "wizard.h"
#include <DMainWindow>

class InstallerWindow : public DTK_WIDGET_NAMESPACE::DMainWindow
{
public:
    explicit InstallerWindow(WizardController &flow);

private:
    WizardController &controller;
    Wizard wizard;
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
};
