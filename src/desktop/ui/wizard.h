#pragma once

#include "pages.h"
#include "profile.h"
#include "storage.h"

class Wizard final : public QWidget
{
public:
    explicit Wizard(WizardController &flow);
    DialogHost dialogs;

private:
    void addPage(WizardPage page, QWidget *widget);
    void render();
    void resizeEvent(QResizeEvent *event) override;

    WizardController &controller;
    QString loadedScan;
    QLabel *heading = label("");
    QStackedWidget *feedback = new QStackedWidget;
    QPlainTextEdit *notice = textPanel("notice", trDde("Message", "提示信息"));
    QStackedWidget *pages = new QStackedWidget;
    QHash<WizardPage, QWidget *> views;
    StoragePage *storage;
    ProfilePage *profile;
    ReviewPage *review;
    ProgressPage *progress;
    QPushButton *back = new QPushButton;
    QPushButton *next = new QPushButton;
};
