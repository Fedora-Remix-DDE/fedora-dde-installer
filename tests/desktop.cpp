#include "ui/wizard.h"
#include "fixtures.h"

#include <QtTest>

#define CHECK(condition) do { if (!(condition)) qFatal("Failed at line %d: %s", __LINE__, #condition); } while (0)

static Object node(QString id, QString path, QString fs, bool disk = false)
{
    return {{"id", id}, {"name", id}, {"path", path}, {"fs", fs}, {"disk", disk},
            {"protected", false}, {"stage1", false}, {"encrypted", false}, {"swap", false},
            {"disks", Array{"sda"}}, {"bytes", "34359738368"}};
}

static void assign(Wizard &wizard, QString id, bool reformat)
{
    wizard.findChild<QPushButton *>("add")->click();
    {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        CHECK(dialog);
        auto *target = dialog->findChild<QComboBox *>("target");
        CHECK(target->findData(id) >= 0);
        target->setCurrentIndex(target->findData(id));
        dialog->findChild<QLineEdit *>("mountPoint")->setText("/");
        dialog->findChild<QCheckBox *>("format")->setChecked(reformat);
        CHECK(dialog->findChild<QPushButton *>("ok")->isEnabled());
        dialog->findChild<QPushButton *>("ok")->click();
    }
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    WizardController flow;
    Wizard wizard(flow);
    QList<Object> messages;
    QObject::connect(&flow, &WizardController::submit, &wizard, [&](const Request &r) { messages.append(message(r)); });
    auto initial = ready("scan-1");
    auto catalog = initial["catalog"].toObject();
    catalog["usable"] = Array{"sda"};
    catalog["devices"] = Array{node("sda", "/dev/sda", "disklabel", true),
                               node("A", "/dev/sda1", "ext4"), node("B", "/dev/sda10", "xfs")};
    initial["catalog"] = catalog;
    flow.receive(snapshot(initial));
    wizard.show();
    app.processEvents();
    auto *next = wizard.findChild<QPushButton *>("next");
    auto *back = wizard.findChild<QPushButton *>("back");
    auto *method = wizard.findChild<QComboBox *>("method");
    auto *changes = wizard.findChild<QListWidget *>("changes");
    wizard.findChild<QListWidget *>("disks")->item(0)->setCheckState(Qt::Checked);
    method->setCurrentIndex(method->findData("manual"));
    assign(wizard, "A", true);
    assign(wizard, "B", false);
    CHECK(changes->count() == 1);
    next->click();
    for (const auto &id : {"username", "password", "passwordConfirmation"})
        wizard.findChild<QLineEdit *>(id)->setText("fixture");
    next->click();
    CHECK(messages.size() == 1);
    auto request = messages.takeFirst();
    CHECK(request["op"] == "preview");
    auto rows = request["layout"].toObject()["rows"].toArray();
    CHECK(rows.size() == 1);
    CHECK(rows.at(0).toObject()["id"] == "B");
    CHECK(!rows.at(0).toObject()["format"].toBool());
    CHECK(rows.at(0).toObject()["fs"] == "xfs");
    auto review = reviewFrame(initial, "manual", "B");
    flow.receive(snapshot(review));
    next->click();
    CHECK(messages.isEmpty());
    back->click();
    CHECK(messages.takeFirst()["op"] == "back");
    flow.receive(snapshot(initial));
    back->click();
    method->setCurrentIndex(method->findData("free"));
    CHECK(changes->count() == 0);
    wizard.findChild<QCheckBox *>("rootBoot")->setChecked(true);
    next->click();
    next->click();
    CHECK(messages.takeFirst()["layout"].toObject()["rootBoot"].toBool());
    review = reviewFrame(initial, "free", "B");
    review["token"] = "preview-2";
    flow.receive(snapshot(review));
    wizard.findChild<QCheckBox *>("approve")->setChecked(true);
    next->click();
    next->click();
    CHECK(messages.size() == 1);
    CHECK(messages.first()["op"] == "commit" && messages.first()["token"] == "preview-2");
    CHECK(!messages.first().contains("layout") && !messages.first().contains("settings"));
    flow.receive(snapshot({{"state", "running"}, {"task", "/task/1"}}));
    CHECK(!flow.mayClose());
    CHECK(wizard.findChild<QLineEdit *>("password")->text().isEmpty());
    flow.receive(snapshot({{"state", "failed"}, {"task", "/task/1"}}));
    CHECK(flow.mayClose() && !back->isVisible() && flow.state() == SessionState::Failed);
    return 0;
}
