#include "transport/client.h"
#include "ui/wizard.h"

#include <QtTest>
#include <memory>
#include <unistd.h>

namespace {
struct Desktop {
    WizardController flow;
    Wizard wizard{flow};
    SessionClient client;
    QSignalSpy finished{&client, &SessionClient::finished};

    Desktop(const QString &directory, const DesktopActions &actions)
        : client(flow, {directory, getuid()}, actions)
    {
        wizard.show();
        client.start();
    }

    QPushButton *button(const char *name) { return wizard.findChild<QPushButton *>(name); }
};
}

class RoundTripTest : public QObject
{
    Q_OBJECT

private slots:
    void fromWidgetsToSession_data()
    {
        QTest::addColumn<QString>("scenario");
        for (auto name : {"explicit-yes", "explicit-no", "scan-retry", "stale-preview", "reconnect", "start-failure",
                          "auto-btrfs", "auto-crypt"})
            QTest::newRow(name) << QString(name);
    }

    void fromWidgetsToSession()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QProcess peer;
        peer.setProcessChannelMode(QProcess::ForwardedChannels);
        peer.start(qEnvironmentVariable("UI_PYTHON"), {"-B", "ui_session.py", directory.path(), scenario});
        QVERIFY(peer.waitForStarted(5000));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(directory.filePath("session.sock")), 15000);

        int launches = 0, reboots = 0;
        DesktopActions actions{[&] { ++launches; return false; }, [&] { ++reboots; return false; }};
        auto desktop = std::make_unique<Desktop>(directory.path(), actions);
        submit(*desktop, scenario);
        if (QTest::currentTestFailed())
            return;

        if (scenario == "reconnect") {
            desktop.reset();
            desktop = std::make_unique<Desktop>(directory.path(), actions);
            QTRY_COMPARE(desktop->flow.state(), SessionState::Installing);
            QCOMPARE(desktop->flow.progress().message, "Resumed simulation");
        }
        auto &flow = desktop->flow;
        const bool success = scenario != "explicit-no" && scenario != "start-failure";
        if (scenario == "start-failure") {
            QCOMPARE(flow.state(), SessionState::Failed);
            QVERIFY(!flow.progress().problem.isEmpty());
        } else {
            QCOMPARE(flow.progress().question, "Continue simulation?");
            QTest::keyClick(&desktop->wizard, Qt::Key_Escape);
            QVERIFY(!flow.busy() && !flow.mayClose());
            desktop->button(success ? "answerYes" : "answerNo")->click();
            QTRY_COMPARE(flow.state(), success ? SessionState::Succeeded : SessionState::Failed);
        }
        desktop->button(success ? "back" : "next")->click();
        const auto &finished = desktop->finished;
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), success ? 0 : 1);
        QVERIFY(finished.first().last().toString().isEmpty());
        QTRY_COMPARE(peer.state(), QProcess::NotRunning);
        QCOMPARE(peer.exitCode(), 0);
        QCOMPARE(launches, 0);
        QCOMPARE(reboots, 0);
    }

private:
    void submit(Desktop &desktop, const QString &scenario)
    {
        auto &flow = desktop.flow;
        auto &wizard = desktop.wizard;
        auto *next = desktop.button("next");
        if (scenario == "scan-retry") {
            QTRY_COMPARE(flow.state(), SessionState::ScanFailed);
            QCOMPARE(flow.notice(), "Simulated scan failure");
            next->click();
        }
        QTRY_COMPARE(flow.state(), SessionState::Ready);
        auto *disks = wizard.findChild<QListWidget *>("disks");
        QCOMPARE(disks->count(), 1);
        const bool automatic = scenario.startsWith("auto-");
        if (automatic) {
            QCOMPARE(disks->item(0)->checkState(), Qt::Checked);
            wizard.findChild<QComboBox *>("scheme")->setCurrentText("BTRFS");
            if (scenario == "auto-crypt") {
                wizard.findChild<QCheckBox *>("encrypt")->setChecked(true);
                for (auto *field : {"passphrase", "passphraseConfirmation"})
                    wizard.findChild<QLineEdit *>(field)->setText("Fixture.xe0921!Quick");
            } else {
                wizard.findChild<QCheckBox *>("rootBoot")->setChecked(true);
            }
        } else {
            disks->item(0)->setCheckState(Qt::Checked);
            auto *method = wizard.findChild<QComboBox *>("method");
            method->setCurrentIndex(method->findData("manual"));
            wizard.findChild<QPushButton *>("add")->click();
            auto *dialog = QApplication::activeModalWidget();
            QVERIFY(dialog);
            auto *target = dialog->findChild<QComboBox *>("target");
            target->setCurrentIndex(target->findData("fixture-part"));
            dialog->findChild<QLineEdit *>("mountPoint")->setText("/");
            dialog->findChild<QPushButton *>("ok")->click();
        }
        next->click();
        QCOMPARE(flow.page(), WizardPage::Profile);
        auto *name = wizard.findChild<QLineEdit *>("username");
        name->setText("root"); // Anaconda rejects an existing reserved account name.
        for (auto *field : {"password", "passwordConfirmation"})
            wizard.findChild<QLineEdit *>(field)->setText("Fixture.xe0921!Quick");
        next->click();
        QTRY_VERIFY(!flow.busy());
        QCOMPARE(flow.page(), WizardPage::Profile);
        QVERIFY(!flow.notice().isEmpty());
        name->setText("testuser");
        next->click();
        QTRY_VERIFY(!flow.busy());
        QVERIFY2(flow.state() == SessionState::Reviewing, qPrintable(flow.notice()));
        QVERIFY(flow.plan());
        if (automatic) {
            QVERIFY(flow.plan()->mounts.contains("/boot/efi"));
            QVERIFY(flow.plan()->mounts.contains("/home"));
            QVERIFY(!flow.plan()->actions.isEmpty());
        } else {
            QCOMPARE(flow.plan()->mounts.value("/"), "fixture-part");
        }
        QCOMPARE(flow.plan()->mounts.contains("/boot"), scenario == "auto-crypt");
        QCOMPARE(flow.plan()->users.first().name, "testuser");
        QVERIFY(!wizard.findChild<QPlainTextEdit *>("review")->toPlainText().contains("Fixture.xe0921!Quick"));
        auto *approve = wizard.findChild<QCheckBox *>("approve");
        approve->setChecked(true);
        next->click();
        next->click();
        if (scenario == "stale-preview") {
            QTRY_COMPARE(flow.state(), SessionState::Ready);
            QCOMPARE(flow.page(), WizardPage::Profile);
            QVERIFY(!flow.plan() && !flow.approved() && !flow.notice().isEmpty());
            QCOMPARE(name->text(), "testuser");
            next->click();
            QTRY_COMPARE(flow.state(), SessionState::Reviewing);
            QVERIFY(!approve->isChecked() && !next->isEnabled());
            approve->setChecked(true);
            next->click();
        }
        QTRY_COMPARE(flow.state(), scenario == "start-failure" ? SessionState::Failed : SessionState::Installing);
        QVERIFY(flow.profile().password.isEmpty());
    }
};

QTEST_MAIN(RoundTripTest)
#include "roundtrip.moc"
