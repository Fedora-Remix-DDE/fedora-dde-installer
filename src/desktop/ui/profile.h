#pragma once

#include "controls.h"

class ProfilePage final : public QWidget
{
public:
    explicit ProfilePage(ProfileDraft &draft);
    void load(const SettingsChoices &settings);
    void clearSecrets();

private:
    ProfileDraft &draft;
    void resizeEvent(QResizeEvent *event) override;
    QBoxLayout *columns = new QBoxLayout(QBoxLayout::LeftToRight, this);
    QLineEdit *user = new QLineEdit;
    QLineEdit *pass = secret("password");
    QLineEdit *confirm = secret("passwordConfirmation");
    QCheckBox *admin = new CheckBox(trDde("Administrator", "管理员"));
    QLineEdit *root = secret("root");
    QLineEdit *rootConfirm = secret("rootConfirmation");
    QLineEdit *host = new QLineEdit;
    Choice *language = new Choice("language");
    Choice *keyboard = new Choice("keyboard");
    Choice *secondary = new Choice("secondary");
    Choice *zone = new Choice("zone");
    Choice *clock = new Choice("clock");
    QCheckBox *ntp = new CheckBox(trDde("Network time", "网络校时"));
    QLineEdit *servers = new QLineEdit;
    QLabel *interfaces = label("");
};
