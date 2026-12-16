import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from dde_session import guard
from dde_session.transaction import Session


class FakeEngine:
    def __init__(self):
        self.planner = self
        self.events = []
        self.identity = "disk-one"
        self.source = "source"
        self.actions = ["new file system"]
        self.failed_at = None

    def reset(self):
        self.events.append("discard")

    def scan(self, rescan):
        self.events.append("scan")
        return {"disk": self.identity}

    def preview(self, catalog, data):
        for step in ("configure", "validate", "apply"):
            self.record(step)
        return {"device": catalog["disk"], "actions": list(self.actions), "image": self.source}

    def record(self, step):
        self.events.append(step)
        if self.failed_at == step:
            raise ValueError(step)

    def fingerprint(self, review):
        return guard.digest(review)

    def arm(self, review, fingerprint):
        current = dict(device=self.identity, actions=self.actions, image=self.source)
        if guard.digest(current) != fingerprint:
            raise ValueError("Stale")
        self.record("arm")

    def start(self, session):
        self.record("start")
        session.task_path = "/task1"

    def recover(self, session):
        self.record("recover")

    def respond(self, value):
        self.events.append(("respond", value))


class TransactionTest(unittest.TestCase):
    def setUp(self):
        self.engine = FakeEngine()
        self.s = Session(self.engine)
        self.scan = self.s.connect()["scan"]

    def preview(self):
        result = self.s.request(dict(op="preview", scan=self.scan, password="private-value"))
        self.assertNotIn("private-value", json.dumps(result))
        return dict(op="commit", scan=self.scan, approved=True, token=result["token"])

    def test_edit_disconnect_and_rescan_revoke_confirmation(self):
        for action in ("back", "disconnect", "rescan"):
            commit = self.preview()
            if action == "disconnect":
                self.s.connect()
            else:
                self.s.request(dict(op=action, scan=self.scan))
            with self.assertRaises(ValueError):
                self.s.request(commit)
        self.assertNotIn("start", self.engine.events)

    def test_apply_is_not_commit_and_replay_is_impossible(self):
        commit = self.preview()
        self.assertEqual(self.engine.events, ["scan", "configure", "validate", "apply"])
        with self.assertRaises(ValueError):
            self.s.request(dict(commit, approved="true"))
        self.s.request(commit)
        for op in ("close", "rescan", "commit"):
            with self.assertRaises(ValueError):
                self.s.request(dict(commit, op=op))
        self.s.question("Proceed?", "yesno")
        state = self.s.connect()
        self.assertEqual(state["task"], "/task1")
        reply = {"op": "respond", "token": state["question"]["token"], "continue": True}
        self.s.request(reply)
        with self.assertRaises(ValueError):
            self.s.request(reply)
        self.s.finish(True)
        self.assertEqual(self.s.connect()["state"], "succeeded")
        with self.assertRaises(ValueError):
            self.s.request(commit)
        self.assertEqual(self.engine.events.count("start"), 1)

    def test_no_cannot_be_reported_as_success(self):
        self.s.request(self.preview())
        self.s.question("Continue?", "yesno")
        self.s.request({"op": "respond", "token": self.s.pending["token"], "continue": False})
        self.s.finish(True)
        self.assertEqual(self.s.state, "failed")
        self.s.question("late", "yesno")
        self.assertIsNone(self.s.pending)

    def test_next_question_inside_reply(self):
        self.s.request(self.preview())
        self.s.question("First?", "yesno")
        original = self.s.pending["token"]
        self.engine.respond = lambda yes: self.s.question("Second?", "yesno")
        reply = {"op": "respond", "token": original, "continue": True}
        result = self.s.request(reply)
        self.assertEqual(result["question"]["message"], "Second?")
        self.assertNotEqual(result["question"]["token"], original)
        with self.assertRaises(ValueError):
            self.s.request(reply)

    def test_refresh_never_restarts_or_confirms_an_unreachable_task(self):
        self.s.request(self.preview())
        recover = self.engine.recover
        def broken(session):
            raise OSError("fixture disconnected")
        self.engine.recover = broken
        self.s.refresh()
        self.assertTrue(self.s.running)
        self.assertTrue(self.s.snapshot()["problem"])
        with self.assertRaises(ValueError):
            self.s.request(dict(op="close"))
        self.engine.recover = recover
        self.s.refresh()
        self.assertFalse(self.s.snapshot()["problem"])
        self.s.finish(True)
        self.s.failure("late")
        self.assertEqual(self.s.state, "succeeded")
        self.assertFalse(self.s.problem)
        self.assertEqual(self.engine.events.count("start"), 1)

    def test_fatal_unblocks_boss_without_offer_to_continue(self):
        self.s.request(self.preview())
        self.s.question("Boot loader failed", "error")
        self.assertIn(("respond", False), self.engine.events)
        self.s.finish(True)
        self.assertEqual(self.s.state, "failed")

    def test_changed_inputs(self):
        for field, value in (("identity", "disk-two"), ("source", "changed"), ("actions", [])):
            commit = self.preview()
            setattr(self.engine, field, value)
            with self.assertRaises(ValueError):
                self.s.request(commit)
            self.assertIsNone(self.s.confirmation)
            self.scan = self.s.request(dict(op="rescan"))["scan"]
        self.assertNotIn("start", self.engine.events)

    def test_failed_preflight_never_reuses_previous_review(self):
        old = self.preview()
        self.s.request(dict(op="back", scan=self.scan))
        for point in ("configure", "validate", "apply", "arm"):
            self.engine.failed_at = point
            with self.assertRaises(ValueError):
                self.s.request(self.preview())
            with self.assertRaises(ValueError):
                self.s.request(old)
        self.assertNotIn("start", self.engine.events)

    def test_lost_start_reply_recovers_same_confirmed_task(self):
        start = self.engine.start
        def lost(session):
            start(session)
            raise OSError("lost reply")
        self.engine.start = lost
        self.engine.recover = lambda session: session.finish(True)
        result = self.s.request(self.preview())
        self.assertEqual(result["state"], "succeeded")
        self.assertEqual(result["task"], "/task1")
        self.assertEqual(self.engine.events.count("start"), 1)

    def test_failed_start_is_terminal(self):
        self.engine.failed_at = "start"
        commit = self.preview()
        self.assertEqual(self.s.request(commit)["state"], "failed")
        with self.assertRaises(ValueError):
            self.s.request(commit)


class ReceiptTest(unittest.TestCase):
    def test_model_devices_and_one_use(self):
        with TemporaryDirectory() as directory:
            receipt = Path(directory) / "confirmed"
            for actions, mounts, disk in (([], {}, "D1"), (["create"], {}, "D1"),
                                          ([], {"/": "wrong"}, "D1"), ([], {}, "D2")):
                guard.authorize([], {}, {"target": "D1"}, receipt)
                self.assertEqual(receipt.stat().st_mode & 0o777, 0o600)
                check = lambda: guard.verify(actions, mounts, receipt, lambda _: {"target": disk})
                if actions or mounts or disk == "D2":
                    with self.assertRaises(RuntimeError):
                        check()
                else:
                    check()
                with self.assertRaises(FileNotFoundError):
                    check()
