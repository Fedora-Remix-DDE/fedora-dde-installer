#pragma once

#include "controls.h"

class ReviewPage final : public QWidget
{
public:
    explicit ReviewPage(WizardController &flow);
    void render(const WizardController &flow, const DeviceCatalog &catalog);

private:
    QPlainTextEdit *summary = textPanel("review", trDde("Installation plan", "安装方案"));
    QCheckBox *approve = new CheckBox(trDde("I approve these changes.", "我已核对变更与警告，同意执行。"));
};

class ProgressPage final : public QWidget
{
public:
    explicit ProgressPage(WizardController &flow);
    QString render(SessionState state, const Progress &activity);

private:
    QPlainTextEdit *status = textPanel("status", trDde("Installation status", "安装状态"));
    QWidget *answers = new QWidget;
    QProgressBar *progress = new QProgressBar;
};
