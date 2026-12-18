#include "core/controller.h"
#include "fixtures.h"
#include <QtTest>

namespace {
using Page = WizardPage;
using State = SessionState;

struct Fixture {
    WizardController flow;
    QList<Object> sent;
    QList<ExitRequest> exits;
    Object initial = ready();

    Fixture()
    {
        QObject::connect(&flow, &WizardController::submit, &flow, [this](const Request &r) { sent << message(r); });
        QObject::connect(&flow, &WizardController::exitRequested, &flow, [this](ExitRequest r) { exits << r; });
        flow.receive(snapshot(initial));
    }

    void preview()
    {
        flow.storage().select({"sda"});
        flow.advance();
        auto &profile = flow.profile();
        profile.user = "fixture";
        profile.password = profile.confirmation = "secret";
        flow.advance();
    }

    void commit()
    {
        preview();
        flow.receive(snapshot(reviewFrame(initial)));
        flow.approve(true);
        flow.advance();
    }
};
}

class ControllerTest : public QObject
{
    Q_OBJECT

private slots:
    void parseFailures()
    {
        for (const QByteArray &bad : QList<QByteArray>{"", "[]", "{}", "{", "{\"state\":\"unknown\"}",
                "{\"state\":\"succeeded\"}", "{\"state\":\"running\"}", "{\"state\":\"review\"}",
                "{\"state\":\"succeeded\",\"task\":\"t\",\"problem\":\"failure\"}",
                "{\"state\":\"running\",\"task\":\"t\",\"question\":{}}",
                "{\"state\":\"running\",\"task\":\"t\",\"step\":1.5}"})
            QVERIFY(!ProtocolCodec::decode(bad));

        auto scan = ready();
        auto catalog = scan["catalog"].toObject();
        auto nodes = catalog["devices"].toArray();
        auto disk = nodes.at(0).toObject();
        for (const auto *key : {"id", "name", "bytes", "protected", "disk", "encrypted", "swap", "stage1"}) {
            auto broken = disk;
            broken.remove(key);
            nodes[0] = broken;
            catalog["devices"] = nodes;
            scan["catalog"] = catalog;
            QVERIFY2(!ProtocolCodec::decode(frame(scan)), key);
        }
        nodes[0] = nodes.at(1);
        catalog["devices"] = nodes;
        scan["catalog"] = catalog;
        QVERIFY(!ProtocolCodec::decode(frame(scan)));

        auto review = reviewFrame(ready());
        auto plan = review["review"].toObject();
        const auto original = plan["model"].toObject();
        for (const auto *key : {"selected", "mounts", "actions", "devices", "bootDevice", "clear", "keepOrder"}) {
            auto model = original;
            model.remove(key);
            plan["model"] = model;
            review["review"] = plan;
            QVERIFY2(!ProtocolCodec::decode(frame(review)), key);
        }
        auto bad = original;
        bad["mounts"] = Object{{"/", "sda1"}};
        plan["model"] = bad;
        review["review"] = plan;
        QVERIFY(!ProtocolCodec::decode(frame(review)));
        bad["mounts"] = Object{{"/", "absent"}, {"/boot/efi", "esp"}};
        plan["model"] = bad;
        review["review"] = plan;
        QVERIFY(!ProtocolCodec::decode(frame(review)));
    }

    void onlyPreselectTheSoleSuggestedDisk()
    {
        auto scan = ready();
        auto catalog = scan["catalog"].toObject();
        catalog["suggested"] = "sda";
        scan["catalog"] = catalog;
        QVERIFY(!ProtocolCodec::decode(frame(scan)));
        catalog["usable"] = Array{"sdb"};
        scan["catalog"] = catalog;
        QVERIFY(!ProtocolCodec::decode(frame(scan)));
        catalog["usable"] = Array{"sda"};
        scan["catalog"] = catalog;
        WizardController flow;
        flow.receive(snapshot(scan));
        QCOMPARE(flow.storage().selected(), QStringList{"sda"});
        flow.storage().select({});
        QVERIFY(flow.storage().selected().isEmpty());
    }

    void previewFailureAndRetry()
    {
        Fixture f;
        f.preview();
        QCOMPARE(f.sent.size(), 1);
        QVERIFY(!f.flow.mayClose());
        f.flow.advance();
        f.flow.back();
        f.flow.rescan();
        f.flow.close(true, true);
        QVERIFY(f.exits.isEmpty());
        QCOMPARE(f.sent.size(), 1);
        auto error = f.initial;
        error["error"] = "correctable";
        f.flow.receive(snapshot(error));
        QVERIFY(!f.flow.busy());
        QCOMPARE(f.flow.notice(), "correctable");
        QCOMPARE(f.flow.page(), Page::Profile);
        QCOMPARE(f.flow.profile().user, "fixture");
        f.flow.advance();
        QCOMPARE(f.sent.at(0), f.sent.at(1));
        f.flow.receive(snapshot(reviewFrame(f.initial)));
        f.flow.approve(true);
        f.flow.back();
        QCOMPARE(f.sent.last()["op"], "back");
        f.flow.receive(snapshot(f.initial));
        QCOMPARE(f.flow.page(), Page::Profile);
        QVERIFY(!f.flow.approved() && !f.flow.plan());
        f.flow.back();
        QCOMPARE(f.flow.storage().selected(), QStringList{"sda"});
    }

    void correctablePreviewFailureKeepsDraftAndSecrets()
    {
        Fixture f;
        f.flow.storage().select({"sda"});
        f.flow.storage().setEncryption(true);
        f.flow.storage().passphrase = f.flow.storage().confirmation = "storage-secret";
        auto &profile = f.flow.profile();
        profile.user = "fixture";
        profile.password = profile.confirmation = "user-secret";
        profile.root = profile.rootConfirmation = "root-secret";
        f.flow.advance();
        f.flow.advance();
        QCOMPARE(f.sent.size(), 1);
        auto error = f.initial;
        error["error"] = "correctable";
        f.flow.receive(snapshot(error));
        QCOMPARE(f.flow.state(), State::Ready);
        QCOMPARE(f.flow.page(), Page::Profile);
        QCOMPARE(f.flow.storage().passphrase, QString("storage-secret"));
        QCOMPARE(f.flow.profile().password, QString("user-secret"));
        QCOMPARE(f.flow.profile().root, QString("root-secret"));
        f.flow.advance();
        QCOMPARE(f.sent.size(), 2);
        QCOMPARE(f.sent.last()["layout"].toObject()["passphrase"].toString(), QString("storage-secret"));
        auto settings = f.sent.last()["settings"].toObject();
        QCOMPARE(settings["users"].toArray().first().toObject()["password"].toString(), QString("user-secret"));
        QCOMPARE(settings["root"].toString(), QString("root-secret"));
    }

    void refusedCommitOnlyAllowsBack()
    {
        Fixture f;
        f.commit();
        QCOMPARE(f.sent.size(), 2);
        QCOMPARE(f.sent.last().size(), 4);
        QCOMPARE(f.sent.last()["op"], "commit");
        auto review = reviewFrame(f.initial);
        review["error"] = "refused";
        f.flow.receive(snapshot(review));
        f.flow.approve(true);
        f.flow.advance();
        QVERIFY(!f.flow.canApprove() && f.flow.canGoBack());
        QCOMPARE(f.sent.size(), 2);
        f.flow.back();
        f.flow.receive(snapshot(f.initial));
        f.flow.advance();
        review["token"] = "new";
        review.remove("error");
        f.flow.receive(snapshot(review));
        QVERIFY(f.flow.canApprove() && !f.flow.approved());
    }

    void invalidatedAtCommit()
    {
        Fixture f;
        f.commit();
        auto error = f.initial;
        error["error"] = "configuration changed";
        f.flow.receive(snapshot(error));
        QCOMPARE(f.flow.page(), Page::Profile);
        QVERIFY(!f.flow.plan() && !f.flow.approved());
        f.flow.advance();
        QCOMPARE(f.sent.last()["op"], "preview");
    }

    void lostCommitCannotReplay()
    {
        Fixture f;
        f.commit();
        f.flow.lost();
        for (auto late : {f.initial, reviewFrame(f.initial), Object{{"state", "succeeded"}, {"task", "/task/1"}}})
            f.flow.receive(snapshot(late));
        QCOMPARE(f.flow.state(), State::Disconnected);
        QVERIFY(f.flow.profile().password.isEmpty());
        QVERIFY(f.flow.storage().passphrase.isEmpty());
        f.flow.close(false, true);
        QVERIFY(f.exits.isEmpty());
        f.flow.approve(true);
        f.flow.advance();
        QCOMPARE(f.sent.size(), 2);
        QCOMPARE(f.exits.size(), 1);
        QCOMPARE(f.exits.first().code, 1);
        QVERIFY(!f.exits.first().restart);
    }

    void staleOrWrongPlan()
    {
        for (auto mode : {"wrong-scan", "wrong-boot", "bad-target", "wrong-clear", "wrong-mode", "no-approval",
                          "wrong-user", "wrong-admin", "unlocked-root", "unexpected-boot"}) {
            Fixture f;
            f.preview();
            auto state = snapshot(reviewFrame(f.initial));
            if (mode == QString("wrong-scan")) state.scan = "old";
            if (mode == QString("wrong-boot")) state.plan->boot = "sdb";
            if (mode == QString("wrong-clear")) state.plan->clear = {"sda"};
            if (mode == QString("bad-target")) state.plan->mounts["/"] = "missing";
            if (mode == QString("wrong-mode")) state.plan->method = Method::Erase;
            if (mode == QString("no-approval")) state.token.clear();
            if (mode == QString("wrong-user")) state.plan->users.first().name = "other";
            if (mode == QString("wrong-admin")) state.plan->users.first().admin = false;
            if (mode == QString("unlocked-root")) state.plan->rootLocked = false;
            if (mode == QString("unexpected-boot")) {
                f.flow.storage().rootBoot = true;
                state.plan->mounts["/boot"] = "sda2";
            }
            f.flow.receive(state);
            QCOMPARE(f.flow.state(), State::Disconnected);
            QVERIFY(!f.flow.canApprove());
            QCOMPARE(f.sent.size(), 1);
        }
    }

    void scanFailureAndRecovery()
    {
        Fixture f;
        f.flow.storage().select({"sda"});
        f.flow.storage().setEncryption(true);
        f.flow.storage().passphrase = "secret";
        f.flow.rescan();
        f.flow.receive(snapshot({{"state", "new"}, {"error", "scan failed"}}));
        QCOMPARE(f.flow.state(), State::ScanFailed);
        QVERIFY(f.flow.storage().passphrase.isEmpty() && f.flow.scanId().isEmpty());
        f.flow.advance();
        QCOMPARE(f.sent.last()["op"], "rescan");
        QVERIFY(!f.sent.last().contains("scan"));
        f.flow.receive(snapshot(ready("replacement")));
        QCOMPARE(f.flow.page(), Page::Storage);
        QVERIFY(f.flow.storage().selected().isEmpty());
        f.flow.advance();
        QCOMPARE(f.flow.page(), Page::Storage);
    }

    void credentialsAndUnavailableDevices()
    {
        Fixture f;
        f.flow.unlock({"sdc1", "secret"});
        f.flow.unlock({"sda2", {}});
        QVERIFY(f.sent.isEmpty());
        f.flow.unlock({"sda2", "secret"});
        QCOMPARE(f.sent.last()["id"], "sda2");
        auto state = f.initial;
        state["error"] = "unlock failed";
        f.flow.receive(snapshot(state));
        f.flow.attach({"192.0.2.1", "iqn.test", {}, "user", "test"});
        QCOMPARE(f.sent.size(), 2);
        QCOMPARE(f.sent.last()["op"], "iscsi");
        f.flow.receive(snapshot(ready("s2")));
        f.flow.storage().select({"sdc"});
        f.flow.advance();
        QCOMPARE(f.flow.page(), Page::Storage);
        QCOMPARE(f.sent.size(), 2);
    }

    void terminalAndAnswerRaces()
    {
        Fixture f;
        f.commit();
        Object ask{{"state", "running"}, {"task", "/task/1"}, {"question", Object{{"token", "q1"}, {"message", "continue?"}}}};
        f.flow.receive(snapshot(ask));
        f.flow.answer(true);
        f.flow.receive(snapshot(ask));
        f.flow.answer(false);
        QCOMPARE(f.sent.size(), 3);
        QVERIFY(f.flow.busy());
        ask["error"] = "retry question";
        f.flow.receive(snapshot(ask));
        f.flow.answer(false);
        QCOMPARE(f.sent.size(), 4);
        f.flow.receive(snapshot({{"state", "failed"}, {"task", "/task/1"}}));
        f.flow.receive(snapshot({{"state", "succeeded"}, {"task", "/task/1"}}));
        f.flow.answer(true);
        f.flow.close(false, true);
        QVERIFY(f.exits.isEmpty());
        QCOMPARE(f.sent.size(), 4);
        QCOMPARE(f.flow.state(), State::Failed);
    }

    void wrongTaskOrUnexpectedSuccess()
    {
        for (const auto *state : {"running", "succeeded"}) {
            Fixture editing;
            editing.flow.receive(snapshot({{"state", state}, {"task", "/old"}}));
            QCOMPARE(editing.flow.state(), State::Disconnected);
            editing.flow.close(false, true);
            QVERIFY(editing.exits.isEmpty());
        }
        for (const auto *state : {"running", "failed", "succeeded"}) {
            Fixture started;
            started.commit();
            started.flow.receive(snapshot({{"state", "running"}, {"task", "/active"}}));
            QCOMPARE(started.flow.state(), State::Installing);
            started.flow.receive(snapshot({{"state", state}, {"task", "/old"}}));
            QCOMPARE(started.flow.state(), State::Disconnected);
            started.flow.advance();
            QCOMPARE(started.exits.size(), 1);
            QVERIFY(!started.exits.first().restart);
        }
    }

    void failureBeforeStart()
    {
        Fixture f;
        f.commit();
        f.flow.receive(snapshot({{"state", "failed"}, {"problem", "could not start"}}));
        QCOMPARE(f.flow.state(), State::Failed);
        QCOMPARE(f.flow.progress().problem, "could not start");
        f.flow.advance();
        QCOMPARE(f.exits.size(), 1);
        QCOMPARE(f.exits.first().code, 1);
        QVERIFY(!f.exits.first().restart);
    }

    void encryptedGrantReplacement()
    {
        Fixture f;
        auto &draft = f.flow.storage();
        draft.select({"sda"});
        draft.setMethod(Method::Advanced);
        VolumeDraft editor(draft, nullptr);
        editor.setAction(Action::Create);
        editor.setPoint("/");
        QVERIFY(editor.valid());
        draft.replace(-1, editor.result("PARTITION", "", "", true));
        draft.passphrase = draft.confirmation = "secret";
        QVERIFY(draft.needsPassphrase());
        editor.setAction(Action::Mount);
        editor.select("sda1");
        editor.setPoint("/");
        QVERIFY(editor.valid());
        draft.replace(-1, editor.result("", "", "", false));
        QCOMPARE(draft.changes().size(), 1);
        QVERIFY(!draft.needsPassphrase() && draft.passphrase.isEmpty());
        QVERIFY(!draft.changes().first().format);
        QVERIFY(draft.select({"sdb"}));
        QVERIFY(draft.changes().isEmpty());
        QCOMPARE(draft.boot, "sdb");
    }
};

QTEST_GUILESS_MAIN(ControllerTest)
#include "controller.moc"
