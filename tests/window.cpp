#include "fixtures.h"
#include "ui/window.h"

#include <DApplication>
#include <QtTest>

namespace {
void settle()
{
    QCoreApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

void capture(QWidget *window, const QString &name)
{
    settle();
    auto folder = qEnvironmentVariable("UI_CAPTURE_DIR");
    if (!folder.isEmpty())
        QTest::qWait(260);
    if (!folder.isEmpty())
        QVERIFY(window->grab().save(folder + '/' + name + ".png"));
}

template <class T> T *get(QWidget *parent, const char *name)
{
    auto *widget = parent->findChild<T *>(name);
    if (!widget)
        qFatal("Missing control %s", name);
    return widget;
}

QPushButton *button(QWidget *parent, const char *name)
{
    return get<QPushButton>(parent, name);
}

QComboBox *combo(QWidget *parent, const char *name)
{
    return get<QComboBox>(parent, name);
}

QDialog *modal()
{
    auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
    if (!dlg)
        qFatal("Expected one active modal dialog");
    return dlg;
}

class WindowFixture : public InstallerWindow
{
public:
    explicit WindowFixture(const Object &initial = ready(), WizardController *presenter = new WizardController)
        : InstallerWindow(*presenter), flow(*presenter)
    {
        flow.setParent(this);
        connect(&flow, &WizardController::submit, this, [this](const Request &r) { messages.append(message(r)); });
        connect(&flow, &WizardController::exitRequested, this, [this](ExitRequest e) { exits.append(e.restart); });
        receive(initial);
        show();
        settle();
    }
    WizardController &flow;
    void disconnected() { flow.lost(); }
    void receive(const Object &response)
    {
        if (auto decoded = ProtocolCodec::decode(frame(response)))
            flow.receive(std::move(*decoded));
        else
            flow.lost();
    }
    void click(const char *name) { button(this, name)->click(); }
    void select(int index = 0)
    {
        get<QListWidget>(this, "disks")->item(index)->setCheckState(Qt::Checked);
    }
    void method(QString name)
    {
        auto *box = combo(this, "method");
        box->setCurrentIndex(box->findData(name));
    }
    void account()
    {
        for (const auto *name : {"username", "password", "passwordConfirmation"})
            get<QLineEdit>(this, name)->setText("fixture");
    }
    QStackedWidget *pages() { return get<QStackedWidget>(this, "pages"); }
    QList<Object> messages;
    QList<bool> exits;
};
}

class WindowTest : public QObject
{
    Q_OBJECT

private slots:
    void repeatedClose()
    {
        WindowFixture w;
        w.select();
        w.click("next");
        w.account();
        auto *name = get<QLineEdit>(&w, "username");
        name->setFocus();
        capture(&w, "system");
        const auto bounds = w.geometry();
        const auto page = w.pages()->geometry();
        const auto user = name->mapTo(&w, QPoint());
        const auto next = button(&w, "next")->geometry();
        for (int i = 0; i < 16; ++i) {
            QTest::keyClick(name, Qt::Key_Escape);
            QVERIFY(!QApplication::activeModalWidget());
            if (i % 2) {
                QEvent quit(QEvent::Quit);
                QCoreApplication::sendEvent(qApp, &quit);
            } else {
                w.windowHandle()->close();
            }
            auto *prompt = modal();
            QCOMPARE(prompt->objectName(), "quitConfirmation");
            w.close();
            w.close();
            QCOMPARE(modal(), prompt);
            QCOMPARE(w.findChildren<QDialog *>("quitConfirmation").size(), 1);
            if (i == 0)
                capture(prompt, "quit");
            if (i % 3 == 0)
                prompt->close();
            else
                QTest::keyClick(prompt, i % 3 == 1 ? Qt::Key_Escape : Qt::Key_Return);
            settle();
            QVERIFY(!QApplication::activeModalWidget());
            QVERIFY(w.findChildren<QDialog *>("quitConfirmation").isEmpty());
            QVERIFY(w.isVisible());
            QCOMPARE(w.geometry(), bounds);
            QCOMPARE(w.pages()->currentIndex(), 1);
            QCOMPARE(w.pages()->geometry(), page);
            QCOMPARE(name->mapTo(&w, QPoint()), user);
            QCOMPARE(name->text(), "fixture");
            QCOMPARE(w.focusWidget(), name);
            QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier, QString(), true, 4);
            QCoreApplication::sendEvent(&w, &repeat);
            QCOMPARE(button(&w, "next")->geometry(), next);
            QVERIFY(w.messages.isEmpty());
            QVERIFY(w.exits.isEmpty());
        }
        qInfo() << "quit-cancel" << 16 << "window" << bounds << "page" << page << "user" << user;
        w.close();
        button(modal(), "discard")->click();
        w.close();
        QCOMPARE(w.exits, QList<bool>{false});
        QVERIFY(get<QLineEdit>(&w, "password")->text().isEmpty());
    }

    void cancelStorage()
    {
        WindowFixture w;
        w.select();
        w.method("advanced");
        auto *area = qobject_cast<QScrollArea *>(w.pages()->currentWidget());
        QVERIFY(area);
        auto *add = button(&w, "add");
        add->setFocus();
        settle();
        area->ensureWidgetVisible(add);
        settle();
        const auto page = w.pages()->geometry();
        const auto pos = add->mapTo(&w, QPoint());
        const int scroll = area->verticalScrollBar()->value();
        qInfo() << "storage-cancel" << 12 << "scroll" << scroll << "add" << pos;
        for (int i = 0; i < 12; ++i) {
            w.click("add");
            auto *editor = modal();
            auto *op = combo(editor, "operation");
            op->setCurrentIndex(op->findData("new"));
            combo(editor, "volumeType")->setCurrentText("LVM");
            if (i == 0)
                capture(editor, "editor");
            w.close();
            QCOMPARE(modal(), editor);
            QVERIFY(!w.findChild<QDialog *>("quitConfirmation"));
            op->showPopup();
            settle();
            QVERIFY(QApplication::activePopupWidget());
            QTest::keyClick(op->view(), Qt::Key_Escape);
            settle();
            QVERIFY(!QApplication::activePopupWidget());
            QCOMPARE(modal(), editor);
            QTest::keyClick(op, Qt::Key_Escape);
            settle();
            QVERIFY(!QApplication::activeModalWidget());
            QCOMPARE(w.pages()->geometry(), page);
            QCOMPARE(area->verticalScrollBar()->value(), scroll);
            QCOMPARE(add->mapTo(&w, QPoint()), pos);
            QCOMPARE(get<QListWidget>(&w, "changes")->count(), 0);
            QVERIFY(w.messages.isEmpty() && w.exits.isEmpty());
        }
    }

    void promptsAndDisconnect()
    {
        WindowFixture w;
        w.click("unlock");
        auto *dialog = modal();
        QCOMPARE(combo(dialog, "target")->count(), 1);
        auto *password = get<QLineEdit>(dialog, "unlockPassword");
        password->setText("fixture");
        combo(dialog, "target")->showPopup();
        settle();
        w.disconnected();
        QVERIFY(!QApplication::activePopupWidget());
        QVERIFY(!QApplication::activeModalWidget());
        QVERIFY(password->text().isEmpty());
        dialog->accept();
        settle();
        QVERIFY(w.messages.isEmpty());
        w.receive(ready("s2"));
        QCOMPARE(w.flow.state(), SessionState::Disconnected);
    }

    void rescanWithOpenEditor()
    {
        WindowFixture w;
        w.click("iscsi");
        get<QLineEdit>(modal(), "portal")->setText("192.0.2.1");
        w.receive(ready("s3"));
        QVERIFY(!QApplication::activeModalWidget());
        w.close();
        QCOMPARE(modal()->objectName(), "quitConfirmation");
        w.disconnected();
        settle();
        QVERIFY(!QApplication::activeModalWidget());
        QVERIFY(w.isEnabled() && w.messages.isEmpty() && w.exits.isEmpty());
        w.click("next");
        QCOMPARE(w.exits, QList<bool>{false});
    }

    void questions()
    {
        WindowFixture w;
        const auto bounds = w.geometry();
        const auto page = w.pages()->geometry();
        w.select();
        w.click("next");
        w.account();
        w.click("next");
        QCOMPARE(w.messages.takeFirst()["op"], "preview");
        w.close();
        QVERIFY(!QApplication::activeModalWidget());
        w.receive(reviewFrame(ready()));
        get<QCheckBox>(&w, "approve")->setChecked(true);
        w.click("next");
        QCOMPARE(w.messages.takeFirst()["op"], "commit");
        // Soft wrapping depends on the fonts available in the RPM buildroot.
        const auto prompt = QStringLiteral("Continue?\n") + QStringLiteral("Detail\n").repeated(100)
                            + QString(2400, 'x');
        Object question{{"token", "ask1"}, {"message", prompt}};
        Object running{{"state", "running"}, {"task", "/task/1"}, {"step", 3}, {"steps", 40}, {"question", question}};
        w.receive(running);
        capture(&w, "question");
        QCOMPARE(w.geometry(), bounds);
        QCOMPARE(w.pages()->geometry(), page);
        auto *text = get<QPlainTextEdit>(&w, "status");
        QVERIFY(text->viewport()->height() >= text->fontMetrics().lineSpacing() * 2);
        qInfo() << "question" << w.geometry() << "page" << page << "text" << text->viewport()->size();
        QTRY_VERIFY(text->verticalScrollBar()->maximum() > 0);
        const auto pos = text->verticalScrollBar()->maximum();
        text->verticalScrollBar()->setValue(pos);
        for (int i = 0; i < 10; ++i) {
            QEvent quit(QEvent::Quit);
            QCoreApplication::sendEvent(qApp, &quit);
            w.close();
            QTest::keyClick(text, Qt::Key_Escape);
            running["step"] = i + 4;
            w.receive(running);
            settle();
            QCOMPARE(w.geometry(), bounds);
            QCOMPARE(w.pages()->geometry(), page);
            QCOMPARE(text->verticalScrollBar()->value(), pos);
            QVERIFY(!QApplication::activeModalWidget());
        }
        QVERIFY(w.messages.isEmpty() && w.exits.isEmpty());
        w.click("answerNo");
        w.receive(running);
        w.click("answerYes");
        QCOMPARE(w.messages.size(), 1);
        auto answer = w.messages.takeFirst();
        QCOMPARE(answer["token"], "ask1");
        QCOMPARE(answer["continue"], false);
        question["token"] = "ask2";
        running["question"] = question;
        w.receive(running);
        w.disconnected();
        QTest::keyClick(&w, Qt::Key_Escape);
        w.click("answerYes");
        QVERIFY(w.messages.isEmpty());
        QVERIFY(button(&w, "next")->isEnabled());
        w.close();
        QCOMPARE(w.exits, QList<bool>{false});
    }

    void mouseAndKeyboardSelection()
    {
        WindowFixture w;
        auto *list = get<QListWidget>(&w, "disks");
        auto *first = list->item(0);
        const auto rect = list->visualItemRect(first);
        QVERIFY(rect.width() <= list->viewport()->width());
        QVERIFY(rect.width() >= list->viewport()->width() - 8);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, rect.center());
        QCOMPARE(first->checkState(), Qt::Checked);
        QCOMPARE(combo(&w, "bootDrive")->currentData(), "sda");
        capture(&w, "selected");
        QTest::keyClick(list, Qt::Key_Space);
        QCOMPARE(first->checkState(), Qt::Unchecked);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, QPoint(rect.right() - 12, rect.center().y()));
        QCOMPARE(first->checkState(), Qt::Checked);
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, list->visualItemRect(list->item(2)).center());
        QCOMPARE(list->item(2)->checkState(), Qt::Unchecked);
        w.click("next");
        auto *admin = get<QCheckBox>(&w, "admin");
        auto image = admin->grab().toImage();
        QVERIFY(!image.isNull());
        QTest::keyClick(admin, Qt::Key_Space);
        QVERIFY(!admin->isChecked());
        QVERIFY(image != admin->grab().toImage());
    }

    void layoutAndMessages()
    {
        WindowFixture w;
        auto *next = button(&w, "next");
        auto *area = qobject_cast<QScrollArea *>(w.pages()->currentWidget());
        QVERIFY(area);
        const QSize screen = w.screen()->availableGeometry().size();
        QVERIFY(w.width() <= screen.width() && w.height() <= screen.height());
        auto bounds = w.geometry();
        const auto page = w.pages()->geometry();
        const auto footer = next->geometry();
        capture(&w, "storage");
        w.click("next");
        settle();
        QCOMPARE(w.pages()->geometry(), page);
        QCOMPARE(next->geometry(), footer);
        auto error = ready();
        auto *notice = get<QPlainTextEdit>(&w, "notice");
        for (const auto &message : {QString(1900, 'x'), QString("problem: <b>test</b>\n").repeated(80)}) {
            error["error"] = message;
            w.receive(error);
            settle();
            QCOMPARE(w.geometry(), bounds);
            QCOMPARE(w.pages()->geometry(), page);
            QCOMPARE(next->geometry(), footer);
            QCOMPARE(notice->toPlainText(), message);
            QVERIFY(notice->verticalScrollBar()->maximum() > 0);
            QVERIFY(notice->width() >= 80);
        }
        qInfo() << "long-error" << bounds << "page" << page << "footer" << footer;
        w.select();
        capture(&w, "long-error");
        w.receive(ready());
        QVERIFY(!notice->isVisible());
        auto *bar = area->horizontalScrollBar();
        QCOMPARE(bar->maximum(), 0);
        w.method("advanced");
        settle();
        QCOMPARE(bar->maximum(), 0);
        w.method("free");
        w.click("next");
        settle();
        auto *system = qobject_cast<QScrollArea *>(w.pages()->currentWidget());
        QVERIFY(system);
        QCOMPARE(system->horizontalScrollBar()->maximum(), 0);
        w.click("next");
        capture(&w, "profile-error");
        QVERIFY(notice->width() >= 80);
        w.account();
        w.click("next");
        QCOMPARE(w.messages.takeFirst()["op"], "preview");
        w.receive(reviewFrame(ready()));
        get<QCheckBox>(&w, "approve")->setChecked(true);
        w.click("next");
        QCOMPARE(w.messages.takeFirst()["op"], "commit");
        w.receive({{"state", "running"}, {"task", "/task/1"}, {"message", QString(2500, 'X')}});
        settle();
        QCOMPARE(w.geometry(), bounds);
        w.receive({{"state", "failed"}, {"task", "/task/1"}, {"problem", QString("long message\n").repeated(200)}});
        settle();
        QCOMPARE(w.geometry(), bounds);
        QVERIFY(w.rect().contains(next->mapTo(&w, next->rect().bottomRight())));
    }

    void storageAndProfileRequest()
    {
        WindowFixture w;
        w.select();
        auto *method = combo(&w, "method");
        QWheelEvent wheel({}, {}, {}, QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(method, &wheel);
        QCOMPARE(method->currentData(), "free");
        QVERIFY(!(get<QListWidget>(&w, "disks")->item(2)->flags() & Qt::ItemIsEnabled));
        for (auto name : {"rootBoot", "hibernate", "encrypt"})
            get<QCheckBox>(&w, name)->setChecked(true);
        for (auto name : {"passphrase", "passphraseConfirmation"})
            get<QLineEdit>(&w, name)->setText("fixture");
        w.select(1);
        w.method("reclaim");
        w.method("free");
        w.click("next");
        QCOMPARE(w.pages()->currentIndex(), 1);
        w.account();
        get<QLineEdit>(&w, "servers")->setText("invalid address");
        get<QCheckBox>(&w, "ntp")->setChecked(false);
        get<QCheckBox>(&w, "admin")->setChecked(false);
        w.click("next");
        QVERIFY(w.messages.isEmpty());
        get<QCheckBox>(&w, "admin")->setChecked(true);
        get<QLineEdit>(&w, "hostname")->setText("host.example");
        combo(&w, "zone")->setCurrentText("Europe/Paris");
        w.click("next");
        QCOMPARE(w.messages.size(), 1);
        const auto preview = w.messages.takeFirst();
        auto layout = preview["layout"].toObject();
        QCOMPARE(layout["disks"].toArray().size(), 2);
        QCOMPARE(layout["boot"], "sda");
        QCOMPARE(layout["fs"], "");
        QCOMPARE(layout["rootBoot"], false);
        for (const auto *flag : {"encrypt", "hibernate"})
            QCOMPARE(layout[flag], true);
        QCOMPARE(layout["passphrase"], "fixture");
        const auto settings = preview["settings"].toObject();
        QCOMPARE(settings["ntp"], false);
        QVERIFY(settings["servers"].toArray().isEmpty());
        auto error = ready();
        error["error"] = "simulation";
        w.receive(error);
        QCOMPARE(w.pages()->currentIndex(), 1);
        w.click("back");
        w.click("rescan");
        QCOMPARE(w.messages.takeFirst()["op"], "rescan");
        w.receive(ready("s2"));
        QVERIFY(get<QLineEdit>(&w, "passphrase")->text().isEmpty());
        w.select();
        w.click("next");
        QCOMPARE(get<QLineEdit>(&w, "hostname")->text(), "host.example");
        QCOMPARE(combo(&w, "zone")->currentText(), "Europe/Paris");
        QVERIFY(!get<QCheckBox>(&w, "ntp")->isChecked());
    }

    void hiddenControlsCannotChangePolicy()
    {
        WindowFixture w;
        w.select();
        auto *encrypt = get<QCheckBox>(&w, "encrypt");
        auto *key = get<QLineEdit>(&w, "passphrase");
        auto *rootBoot = get<QCheckBox>(&w, "rootBoot");
        rootBoot->setChecked(true);
        encrypt->setChecked(true);
        QVERIFY(!rootBoot->isEnabled());
        QVERIFY(!rootBoot->isChecked());
        key->setText("fixture");
        key->parentWidget()->hide();
        rootBoot->hide();
        encrypt->hide();
        w.click("next");
        QCOMPARE(w.flow.page(), WizardPage::Storage);
        QVERIFY(!w.flow.notice().isEmpty());
        get<QLineEdit>(&w, "passphraseConfirmation")->setText("fixture");
        w.click("next");
        w.account();
        w.click("next");
        QCOMPARE(w.messages.size(), 1);
        const auto layout = w.messages.takeFirst()["layout"].toObject();
        QCOMPARE(layout["encrypt"], true);
        QCOMPARE(layout["rootBoot"], false);
        QCOMPARE(layout["passphrase"], "fixture");
    }

    void failedDeviceRequests()
    {
        WindowFixture w;
        w.select();
        w.click("unlock");
        auto *dialog = modal();
        auto *password = get<QLineEdit>(dialog, "unlockPassword");
        QVERIFY(!button(dialog, "ok")->isEnabled());
        password->setText("fixture");
        button(dialog, "ok")->click();
        QVERIFY(password->text().isEmpty());
        QCOMPARE(w.messages.size(), 1);
        auto request = w.messages.takeFirst();
        QCOMPARE(request["op"], "unlock");
        QCOMPARE(request["id"], "sda2");
        QCOMPARE(request["password"], "fixture");
        auto error = ready();
        error["error"] = "simulated rejection";
        w.receive(error);
        QCOMPARE(w.flow.storage().selected(), QStringList{"sda"});
        w.click("iscsi");
        dialog = modal();
        password = get<QLineEdit>(dialog, "iscsiPassword");
        get<QLineEdit>(dialog, "portal")->setText("  192.0.2.1 ");
        get<QLineEdit>(dialog, "iqn")->setText("iqn.test");
        password->setText("fixture");
        button(dialog, "ok")->click();
        QVERIFY(password->text().isEmpty());
        QCOMPARE(w.messages.size(), 1);
        request = w.messages.takeFirst();
        QCOMPARE(request["op"], "iscsi");
        QCOMPARE(request["address"], "192.0.2.1");
        QCOMPARE(request["target"], "iqn.test");
        w.receive(error);
        w.click("iscsi");
        QVERIFY(get<QLineEdit>(modal(), "iscsiPassword")->text().isEmpty());
        modal()->reject();
        w.click("rescan");
        w.receive(ready("refreshed"));
        QVERIFY(w.flow.storage().selected().isEmpty());
        QCOMPARE(combo(&w, "bootDrive")->currentIndex(), -1);
        w.click("next");
        QCOMPARE(w.flow.page(), WizardPage::Storage);
    }

    void reclaimAndReinstall()
    {
        WindowFixture w;
        w.select();
        w.method("reclaim");
        w.click("add");
        auto *editor = modal();
        auto *target = combo(editor, "target");
        QCOMPARE(combo(editor, "operation")->currentData(), "shrink");
        QCOMPARE(target->findData("sda"), -1);
        target->setCurrentIndex(target->findData("sda1"));
        auto *size = get<QSpinBox>(editor, "sizeMiB");
        size->setValue(32768);
        QVERIFY(!button(editor, "ok")->isEnabled());
        size->setValue(32767);
        QVERIFY(button(editor, "ok")->isEnabled());
        button(editor, "ok")->click();
        w.click("next");
        w.account();
        w.click("next");
        QCOMPARE(w.messages.size(), 1);
        const auto rows = w.messages.takeFirst()["layout"].toObject()["rows"].toArray();
        QCOMPARE(rows.size(), 1);
        const Object shrink{{"id", "sda1"}, {"op", "shrink"}, {"mib", 32767}};
        QCOMPARE(rows.first().toObject(), shrink);
        w.receive(ready());
        w.click("back");
        w.method("reinstall");
        w.click("next");
        QCOMPARE(w.flow.page(), WizardPage::Storage);
        QVERIFY(!w.flow.notice().isEmpty());

        auto replacement = ready("new");
        auto catalog = replacement["catalog"].toObject();
        Object mounts{{"/", "sda1"}, {"/home", "home"}};
        auto devices = catalog["devices"].toArray();
        auto home = devices.at(1).toObject();
        home["id"] = "home";
        home["name"] = "home";
        home["path"] = "/dev/sda3";
        devices.append(home);
        catalog["devices"] = devices;
        catalog["systems"] = Array{Object{{"name", "Fixture"}, {"mounts", mounts}, {"scheme", "PLAIN"}}};
        replacement["catalog"] = catalog;
        w.receive(replacement);
        w.select();
        w.method("reinstall");
        QVERIFY(!get<QCheckBox>(&w, "rootBoot")->isVisible());
        QVERIFY(w.flow.storage().reinstallTarget());
        QCOMPARE(combo(&w, "systems")->count(), 1);
        QCOMPARE(combo(&w, "systems")->currentData(), "sda1");
        get<QListWidget>(&w, "disks")->item(0)->setCheckState(Qt::Unchecked);
        QCOMPARE(combo(&w, "systems")->currentIndex(), -1);
        QVERIFY(!w.flow.storage().reinstallTarget());
        w.select();
        QCOMPARE(combo(&w, "systems")->currentData(), "sda1");
        w.click("next");
        w.click("next");
        QCOMPARE(w.messages.size(), 1);
        const auto layout = w.messages.takeFirst()["layout"].toObject();
        QCOMPARE(layout["mode"], "reinstall");
        QCOMPARE(layout["system"], "sda1");
        QCOMPARE(layout["scheme"], "PLAIN");
        QCOMPARE(layout["fs"], "");
        QVERIFY(layout["rows"].toArray().isEmpty());
    }

    void factoryConstraints()
    {
        WindowFixture w;
        w.select();
        auto *scheme = combo(&w, "scheme");
        auto *rootBoot = get<QCheckBox>(&w, "rootBoot");
        rootBoot->setChecked(true);
        scheme->setCurrentText("LVM");
        QVERIFY(!rootBoot->isEnabled() && !rootBoot->isChecked());
        scheme->setCurrentText("BTRFS");
        QVERIFY(rootBoot->isEnabled());
        w.method("advanced");
        w.click("add");
        auto *editor = modal();
        auto *op = combo(editor, "operation");
        op->setCurrentIndex(op->findData("new"));
        auto *type = combo(editor, "volumeType");
        auto *cipher = get<QCheckBox>(editor, "volumeEncrypt");
        auto *point = get<QLineEdit>(editor, "mountPoint");
        type->setCurrentText("LVM");
        cipher->setChecked(true);
        point->setText("/boot/efi");
        QCOMPARE(type->currentText(), "PARTITION");
        QVERIFY(!type->isEnabled() && !cipher->isEnabled() && !cipher->isChecked());
        point->setText("/");
        QVERIFY(type->isEnabled() && cipher->isEnabled());
        type->setCurrentText("LVM_THINP");
        QVERIFY(!cipher->isEnabled());
        combo(editor, "formatType")->setCurrentText("swap");
        QCOMPARE(type->findText("LVM_THINP"), -1);
        QVERIFY(cipher->isEnabled());
        editor->reject();
    }

    void volumeChanges()
    {
        WindowFixture w;
        w.select();
        w.method("advanced");
        w.click("add");
        auto *editor = modal();
        auto *operation = combo(editor, "operation");
        auto *device = combo(editor, "target");
        auto *fs = combo(editor, "formatType");
        auto *size = get<QSpinBox>(editor, "sizeMiB");
        auto *point = get<QLineEdit>(editor, "mountPoint");
        QCOMPARE(device->currentIndex(), -1);
        QVERIFY(!button(editor, "ok")->isEnabled());
        QTest::keyClick(editor, Qt::Key_Return);
        editor->accept();
        QCOMPARE(modal(), editor);
        QCOMPARE(get<QListWidget>(&w, "changes")->count(), 0);
        device->setCurrentIndex(device->findData("sda2"));
        QCOMPARE(fs->currentText(), "luks");
        operation->setCurrentIndex(operation->findData("delete"));
        QCOMPARE(device->findData("sda"), -1);
        QCOMPARE(device->currentIndex(), -1);
        operation->setCurrentIndex(operation->findData("new"));
        QCOMPARE(fs->findText("luks"), -1);
        QCOMPARE(fs->currentText(), "ext4");
        point->setText("/boot/efi");
        QCOMPARE(fs->currentText(), "efi");
        QCOMPARE(size->value(), 600);
        point->setText("/boot");
        QCOMPARE(fs->currentText(), "ext4");
        QCOMPARE(size->value(), 2560);
        point->setText("/home");
        QCOMPARE(size->value(), 2048);
        point->setText("/");
        QCOMPARE(size->value(), 12288);
        fs->setCurrentText("swap");
        QVERIFY(point->isHidden());
        QCOMPARE(size->value(), 8192);
        fs->setCurrentText("xfs");
        QVERIFY(!point->isHidden());
        size->setValue(18000);
        point->setText("/home");
        point->setText("/");
        QCOMPARE(size->value(), 18000);
        point->setText("/boot/efi");
        size->setValue(599);
        QVERIFY(!button(editor, "ok")->isEnabled());
        size->setValue(600);
        QVERIFY(button(editor, "ok")->isEnabled());
        point->setText("/boot");
        size->setValue(2559);
        QVERIFY(!button(editor, "ok")->isEnabled());
        size->setValue(2560);
        QVERIFY(button(editor, "ok")->isEnabled());
        point->setText("/");
        QVERIFY(!button(editor, "ok")->isEnabled());
        size->setValue(18000);
        QVERIFY(button(editor, "ok")->isEnabled());
        button(editor, "ok")->click();
        w.click("add");
        operation = combo(modal(), "operation");
        operation->setCurrentIndex(operation->findData("new"));
        get<QLineEdit>(modal(), "mountPoint")->setText("/boot");
        button(modal(), "ok")->click();
        auto *changes = get<QListWidget>(&w, "changes");
        QCOMPARE(changes->count(), 2);
        changes->setCurrentRow(0);
        w.click("modify");
        QCOMPARE(combo(modal(), "formatType")->currentText(), "xfs");
        get<QSpinBox>(modal(), "sizeMiB")->setValue(19000);
        button(modal(), "ok")->click();
        w.click("next");
        w.account();
        w.click("next");
        QCOMPARE(w.messages.size(), 1);
        const auto rows = w.messages.takeFirst()["layout"].toObject()["rows"].toArray();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toObject()["mib"], 19000);
        QCOMPARE(rows.at(0).toObject()["point"], "/");
        QCOMPARE(rows.at(1).toObject()["point"], "/boot");
        QCOMPARE(rows.at(1).toObject()["mib"], 2560);
    }

    void reviewAndExit()
    {
        WindowFixture w;
        const auto bounds = w.geometry();
        const auto page = w.pages()->geometry();
        w.select();
        w.method("erase");
        w.click("next");
        w.account();
        w.click("next");
        QCOMPARE(w.messages.takeFirst()["op"], "preview");
        auto review = reviewFrame(ready(), "erase");
        w.receive(review);
        auto *approve = get<QCheckBox>(&w, "approve");
        auto *summary = get<QPlainTextEdit>(&w, "review");
        QVERIFY(summary->toPlainText().contains("review-warning"));
        QVERIFY(summary->toPlainText().contains("DESTROY"));
        QVERIFY(summary->toPlainText().contains("/dev/sda1"));
        approve->setChecked(true);
        capture(&w, "review");
        QCOMPARE(w.geometry(), bounds);
        QCOMPARE(w.pages()->geometry(), page);
        w.close();
        QTest::keyClick(modal(), Qt::Key_Escape);
        QVERIFY(approve->isChecked());
        review["token"] = "plan-2";
        w.receive(review);
        QVERIFY(!approve->isChecked());
        w.click("next");
        QVERIFY(w.messages.isEmpty());
        approve->setChecked(true);
        w.click("next");
        w.close();
        QCOMPARE(w.messages.size(), 1);
        QCOMPARE(w.messages.takeFirst()["token"], "plan-2");
        QVERIFY(w.exits.isEmpty() && !QApplication::activeModalWidget());
        w.receive({{"state", "running"}, {"task", "/task/1"}});
        w.receive({{"state", "succeeded"}, {"task", "/task/1"}});
        capture(&w, "success");
        QCOMPARE(w.geometry(), bounds);
        QCOMPARE(w.pages()->geometry(), page);
        QVERIFY(button(&w, "next")->isEnabled() && button(&w, "back")->isEnabled());
        w.click("back");
        w.click("next");
        QCOMPARE(w.exits, QList<bool>{false});
    }

    void closeWhileConnecting()
    {
        WindowFixture w;
        w.receive({{"state", "new"}, {"error", "waiting"}});
        w.close();
        QCOMPARE(w.exits, QList<bool>{false});
        w.receive({{"state", "running"}, {"task", "/task/1"}, {"error", "Installation in progress."}});
        QVERIFY(get<QPlainTextEdit>(&w, "status")->isEnabled());
        w.windowHandle()->close();
        QCOMPARE(w.exits.size(), 1);
        w.receive({{"state", "failed"}, {"task", "/task/1"}});
        w.click("next");
        QCOMPARE(w.exits.size(), 2);
        QVERIFY(!w.exits.last());
    }

    void staleReview()
    {
        WindowFixture w;
        w.receive(ready("new-scan"));
        auto stale = reviewFrame(ready());
        w.receive(stale);
        QCOMPARE(w.pages()->currentIndex(), 3);
        QVERIFY(!get<QCheckBox>(&w, "approve")->isVisible());
        w.click("next");
        QVERIFY(w.messages.isEmpty());
        QCOMPARE(w.exits, QList<bool>{false});
    }

    void restartOnlyAfterSuccess()
    {
        WindowFixture w(Object{{"state", "succeeded"}, {"task", "/task/1"}});
        w.click("next");
        w.close();
        QCOMPARE(w.exits, QList<bool>{true});
    }
};

int main(int argc, char **argv)
{
    QTemporaryDir config;
    qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
    qputenv("XDG_CACHE_HOME", config.path().toUtf8());
    DTK_WIDGET_NAMESPACE::DApplication app(argc, argv);
    QLocale::setDefault(QLocale(qEnvironmentVariable("UI_TEST_LOCALE", "zh_CN")));
    app.setQuitOnLastWindowClosed(false);
    WindowTest tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "window.moc"
