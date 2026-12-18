#include "transport/client.h"
#include "fixtures.h"

#include <QLocalServer>
#include <QtTest>
#include <unistd.h>

namespace {
using State = SessionState;

class Service
{
public:
    QTemporaryDir dir;
    QLocalServer server;
    QLocalSocket *peer = nullptr;
    WizardController flow;
    int launches = 0, restarts = 0;
    bool launchResult = true, restartResult = true;
    std::function<void()> onLaunch;
    SessionClient client;
    QSignalSpy finished;

    explicit Service(int replyMs = 3000, uid_t owner = getuid())
        : client(flow, {dir.path(), owner, 5, 12, replyMs, 5, 20},
                 {[this] { ++launches; if (onLaunch) onLaunch(); return launchResult; },
                  [this] { ++restarts; return restartResult; }}),
          finished(&client, &SessionClient::finished)
    {
        if (!dir.isValid())
            qFatal("Cannot create temporary service directory");
    }

    void connectClient()
    {
        if (!server.listen(dir.filePath("session.sock")))
            qFatal("Cannot open local test socket");
        client.start();
        if (!QTest::qWaitFor([this] { return server.hasPendingConnections(); }, 2000))
            qFatal("No test client");
        peer = server.nextPendingConnection();
    }

    void reply(const Object &data)
    {
        const auto encoded = frame(data);
        if (peer->write(encoded) != encoded.size())
            qFatal("Cannot send test reply");
        peer->flush();
    }

    Object request()
    {
        if (!QTest::qWaitFor([this] { return peer->canReadLine(); }, 2000))
            return {};
        return QJsonDocument::fromJson(peer->readLine()).object();
    }

    void status(const QByteArray &code)
    {
        QFile file(dir.filePath("exit-status"));
        if (!file.open(QIODevice::WriteOnly) || file.write(code) != code.size())
            qFatal("Cannot publish simulated status");
    }

    void edit()
    {
        flow.storage().select({"sda"});
        flow.advance();
        flow.profile().user = "fixture";
        flow.profile().password = flow.profile().confirmation = "test";
    }
};
}

class ClientTest : public QObject
{
    Q_OBJECT

private slots:
    void splitAndCoalescedFrames()
    {
        Service s;
        s.connectClient();
        const QByteArray data = frame(ready());
        s.peer->write(data.left(data.size() / 2));
        s.peer->flush();
        QTest::qWait(20);
        QCOMPARE(s.flow.state(), State::Starting);
        auto next = ready("s2");
        s.peer->write(data.mid(data.size() / 2) + frame(next));
        s.peer->flush();
        QTRY_COMPARE(s.flow.scanId(), "s2");
        QCOMPARE(s.launches, 0);
        s.edit();
        s.flow.advance();
        auto request = s.request();
        QCOMPARE(request["scan"], "s2");
        QCOMPARE(request["op"], "preview");
        s.reply(reviewFrame(next));
        QTRY_COMPARE(s.flow.state(), State::Reviewing);
        s.flow.approve(true);
        s.flow.advance();
        s.flow.advance();
        const auto commit = s.request();
        QCOMPARE(commit["op"], "commit");
        QCOMPARE(commit["token"], "plan-1");
        QVERIFY(!commit.contains("layout") && !commit.contains("settings"));
        s.peer->write(frame({{"state", "running"}, {"task", "/task/1"}}) + frame({{"state", "succeeded"}, {"task", "/task/1"}}));
        s.peer->flush();
        QTRY_COMPARE(s.flow.state(), State::Succeeded);
        QVERIFY(!s.peer->canReadLine());
        QCOMPARE(s.restarts, 0);
    }

    void disconnectAtCommit()
    {
        Service s;
        s.connectClient();
        s.reply(ready());
        QTRY_COMPARE(s.flow.state(), State::Ready);
        s.edit();
        s.flow.advance();
        QCOMPARE(s.request()["op"], "preview");
        s.reply(reviewFrame(ready()));
        QTRY_COMPARE(s.flow.state(), State::Reviewing);
        s.flow.approve(true);
        s.flow.advance();
        QCOMPARE(s.request()["op"], "commit");
        s.peer->disconnectFromServer();
        QTRY_COMPARE(s.flow.state(), State::Disconnected);
        QVERIFY(!s.flow.plan() && s.flow.profile().password.isEmpty());
        s.client.start();
        QTest::qWait(30);
        QVERIFY(!s.server.hasPendingConnections());
        s.flow.advance();
        QCOMPARE(s.finished.size(), 1);
        QCOMPARE(s.finished.first().first().toInt(), 1);
        QCOMPARE(s.restarts, 0);
        QCOMPARE(s.launches, 0);
    }

    void launchAndConnectionFailure()
    {
        for (bool launch : {false, true}) {
            Service s;
            s.launchResult = launch;
            s.client.start();
            s.client.start();
            QTRY_COMPARE(s.flow.state(), State::Disconnected);
            QCOMPARE(s.launches, 1);
            QVERIFY(!s.flow.notice().isEmpty());
            QVERIFY(s.flow.mayClose());
        }
    }

    void startupErrorIsReportedBeforeRetryTimeout()
    {
        Service s(3000);
        s.onLaunch = [&s] {
            QFile error(s.dir.filePath("startup-error"));
            if (!error.open(QIODevice::WriteOnly) || error.write("dbus-launch failed\n") < 0)
                qFatal("Cannot write simulated startup error");
            error.close();
            s.status("1");
        };
        s.client.start();
        QTRY_COMPARE(s.flow.state(), State::Disconnected);
        QVERIFY(s.flow.notice().contains("dbus-launch failed"));
        QCOMPARE(s.launches, 1);
        QVERIFY(s.flow.mayClose());
    }

    void unexpectedOwner()
    {
        Service s(2000, getuid() + 1);
        s.connectClient();
        QTRY_COMPARE(s.flow.state(), State::Disconnected);
        QVERIFY(!s.flow.notice().isEmpty());
        QCOMPARE(s.launches, 0);
    }

    void noReply()
    {
        Service s(100);
        s.connectClient();
        QTRY_COMPARE(s.flow.state(), State::Disconnected);
        QCOMPARE(s.launches, 0);
        QVERIFY(s.flow.mayClose());
    }

    void oversizedRequestIsNotWritten()
    {
        Service s;
        s.connectClient();
        s.reply(ready());
        QTRY_COMPARE(s.flow.state(), State::Ready);
        s.edit();
        s.flow.profile().hostname = QString(ProtocolCodec::requestLimit, 'a');
        s.flow.advance();
        QVERIFY(!s.flow.busy());
        QVERIFY(!s.flow.notice().isEmpty());
        QCOMPARE(s.flow.page(), WizardPage::Profile);
        QCOMPARE(s.flow.profile().user, "fixture");
        s.flow.profile().hostname = "corrected";
        s.flow.advance();
        QCOMPARE(s.request()["settings"].toObject()["hostname"], "corrected");
    }

    void malformedOrTruncated()
    {
        for (const auto &bad : QList<QByteArray>{"{bad}\n", "[]\n", "{\"state\":\"ready\"}\n",
                                                "{\"state\":\"succeeded\"", QByteArray(ProtocolCodec::snapshotLimit + 1, 'X')}) {
            Service s;
            s.connectClient();
            s.peer->write(bad);
            s.peer->flush();
            if (bad.endsWith('"'))
                s.peer->disconnectFromServer();
            QTRY_COMPARE(s.flow.state(), State::Disconnected);
            QCOMPARE(s.restarts, 0);
            QVERIFY(!s.flow.canApprove());
        }
    }

    void refusedClose()
    {
        Service s;
        s.connectClient();
        s.reply({{"state", "new"}, {"error", "unavailable"}});
        QTRY_COMPARE(s.flow.state(), State::ScanFailed);
        s.flow.close(false, false);
        QCOMPARE(s.request()["op"], "close");
        s.reply({{"state", "running"}, {"task", "/task/1"}, {"error", "in progress"}});
        QTRY_COMPARE(s.flow.state(), State::Installing);
        QVERIFY(!s.flow.mayClose());
        QVERIFY(s.finished.isEmpty());
        s.reply({{"state", "failed"}, {"task", "/task/1"}});
        QTRY_COMPARE(s.flow.state(), State::Failed);
        s.flow.advance();
        QCOMPARE(s.request()["op"], "close");
        s.status("1");
        s.reply({{"state", "failed"}, {"task", "/task/1"}});
        s.peer->disconnectFromServer();
        QTRY_COMPARE(s.finished.size(), 1);
        QCOMPARE(s.finished.first().first().toInt(), 1);
        QVERIFY(s.finished.first().last().toString().isEmpty());
    }

    void previewTimeoutAndQuietInstallation()
    {
        Service s(250);
        s.connectClient();
        s.reply(ready());
        QTRY_COMPARE(s.flow.state(), State::Ready);
        s.edit();
        s.flow.advance();
        QCOMPARE(s.request()["op"], "preview");
        s.peer->write("{");
        s.peer->flush();
        QTRY_COMPARE(s.flow.state(), State::Disconnected);
        QVERIFY(!s.flow.canApprove());
        QVERIFY(s.flow.profile().password.isEmpty());

        Service running(250);
        running.connectClient();
        running.reply({{"state", "running"}, {"task", "/active"}});
        QTRY_COMPARE(running.flow.state(), State::Installing);
        QTest::qWait(350);
        QCOMPARE(running.flow.state(), State::Installing);
        QVERIFY(!running.flow.mayClose());
    }

    void badCloseNeverRestarts()
    {
        for (const auto &ack : {Object{{"state", "succeeded"}, {"task", "/old"}},
                                Object{{"state", "failed"}, {"task", "/current"}},
                                Object{{"state", "succeeded"}, {"task", "/current"}, {"error", "denied"}},
                                Object{}}) {
            Service s(250);
            s.connectClient();
            s.reply({{"state", "succeeded"}, {"task", "/current"}});
            QTRY_COMPARE(s.flow.state(), State::Succeeded);
            s.flow.advance();
            QCOMPARE(s.request()["op"], "close");
            s.status("0");
            if (!ack.isEmpty()) {
                s.reply(ack);
                s.peer->disconnectFromServer();
            }
            QTRY_COMPARE(s.finished.size(), 1);
            QCOMPARE(s.finished.first().first().toInt(), 1);
            QVERIFY(!s.finished.first().last().toString().isEmpty());
            QCOMPARE(s.restarts, 0);
        }
    }

    void cleanupOutcomes_data()
    {
        QTest::addColumn<QByteArray>("status");
        QTest::addColumn<bool>("ack");
        QTest::addColumn<bool>("restart");
        QTest::addColumn<bool>("launchOk");
        QTest::addColumn<int>("code");
        QTest::addColumn<bool>("warn");
        QTest::newRow("delayed-ok") << QByteArray("0") << true << true << true << 0 << false;
        QTest::newRow("return-live") << QByteArray("0") << true << false << true << 0 << false;
        QTest::newRow("restart-unavailable") << QByteArray("0") << true << true << false << 0 << true;
        QTest::newRow("missing") << QByteArray() << true << true << true << 1 << true;
        QTest::newRow("wrong-code") << QByteArray("2") << true << true << true << 1 << true;
        QTest::newRow("invalid-code") << QByteArray("0text") << true << true << true << 1 << true;
        QTest::newRow("no-ack") << QByteArray("0") << false << true << true << 1 << true;
    }

    void cleanupOutcomes()
    {
        QFETCH(QByteArray, status);
        QFETCH(bool, ack);
        QFETCH(bool, restart);
        QFETCH(bool, launchOk);
        QFETCH(int, code);
        QFETCH(bool, warn);
        Service s;
        s.restartResult = launchOk;
        s.connectClient();
        s.reply({{"state", "succeeded"}, {"task", "/task/1"}});
        QTRY_COMPARE(s.flow.state(), State::Succeeded);
        s.flow.close(false, restart);
        s.flow.close(false, true);
        QCOMPARE(s.request()["op"], "close");
        if (ack)
            s.reply({{"state", "succeeded"}, {"task", "/task/1"}});
        else
            s.status("0");
        s.peer->disconnectFromServer();
        QTest::qWait(10);
        QCOMPARE(s.restarts, 0);
        if (!status.isNull() && ack)
            s.status(status);
        QTRY_COMPARE(s.finished.size(), 1);
        QCOMPARE(s.restarts, int(restart && !code));
        QCOMPARE(s.finished.first().first().toInt(), code);
        QCOMPARE(!s.finished.first().last().toString().isEmpty(), warn);
    }
};

QTEST_GUILESS_MAIN(ClientTest)
#include "client.moc"
