#pragma once

#include "controls.h"

class StoragePage final : public QWidget
{
public:
    StoragePage(WizardController &controller, DialogHost &dialogs);
    void load();
    void clearSecrets();

private:
    WizardController &controller;
    StorageDraft &draft;
    DialogHost &dialogs;
    QListWidget *disks = new QListWidget;
    Choice *boot = new Choice("bootDrive");
    Choice *mode = new Choice("method");
    Choice *scheme = new Choice("scheme");
    Choice *filesystem = new Choice("filesystem");
    Choice *systems = new Choice("systems");
    QCheckBox *encrypt = new CheckBox(trDde("Encrypt system", "加密系统"));
    QCheckBox *rootBoot = new CheckBox(trDde("Keep /boot inside /", "将 /boot 放在根文件系统内"));
    QCheckBox *hibernate = new CheckBox(trDde("Hibernation", "休眠"));
    QCheckBox *keepOrder = new CheckBox(trDde("Keep firmware boot order", "保留固件启动顺序"));
    QLineEdit *key = secret("passphrase");
    QLineEdit *confirm = secret("passphraseConfirmation");
    void resizeEvent(QResizeEvent *event) override;
    QBoxLayout *header = new QBoxLayout(QBoxLayout::LeftToRight);
    QLabel *capacity = label("");
    QPushButton *iscsi = new QPushButton("iSCSI");
    QGroupBox *automatic = new QGroupBox;
    QGroupBox *editor = new QGroupBox;
    QGroupBox *password = new QGroupBox;
    QListWidget *changes = new QListWidget;
    QPushButton *unlockButton = new QPushButton(trDde("Unlock LUKS", "解锁 LUKS"));
    QPushButton *add = new QPushButton(trDde("Add change", "添加变更"));
    QPushButton *modify = new QPushButton(trDde("Edit", "编辑"));
    QPushButton *remove = new QPushButton(trDde("Undo change", "撤销变更"));
    void updateActions();
    void updateSelection();
    void renderSettings();
    void renderRows(int selection = -1);
    void edit(int index);
    void unlock();
    void attach();
};
