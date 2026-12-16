"""The UI can approve only the last preview. A lost reply cannot start another task."""
import secrets

from .scope import require


def token():
    return secrets.token_hex(16)


class Session:
    def __init__(self, engine):
        self.engine = engine
        self.state = "new"
        self.scan_id = self.confirmation = self.fingerprint = None
        self.catalog = self.review = None
        self.message = self.problem = self.task_path = ""
        self.step = self.steps = 0
        self.pending = None
        self.aborting = False
        self.contact_error = ""
        self.closed = False
        self.changed = False

    @property
    def running(self):
        return self.state == "running"

    def snapshot(self):
        self.changed = False
        return dict(state=self.state, scan=self.scan_id, token=self.confirmation,
                    catalog=self.catalog if self.state == "ready" else None,
                    review=self.review, question=self.pending, message=self.message,
                    problem=self.problem or self.contact_error, step=self.step, steps=self.steps, task=self.task_path)

    def discard(self):
        self.confirmation = self.review = self.fingerprint = None
        self.state = "ready"
        self.engine.planner.reset()

    def connect(self):
        if self.state == "review":
            self.discard()
        if self.state == "new":
            self.scan(False)
        self.refresh()
        return self.snapshot()

    def refresh(self):
        """Reconcile missed signals without repeating Start or a user response."""
        if not self.running:
            return
        try:
            self.engine.recover(self)
            error = ""
        except Exception:
            if not self.running:
                return
            error = "Cannot reach the installation task. Waiting for Anaconda. Do not restart."
        if self.contact_error != error:
            self.contact_error = error
            self.changed = True

    def scan(self, rescan):
        self.state = "new"
        self.scan_id = self.catalog = None
        self.catalog = self.engine.scan(rescan)
        self.scan_id = token()
        self.state = "ready"

    def request(self, data):
        operation = data["op"]
        if operation == "status":
            return self.snapshot()
        if operation == "close":
            require(not self.running, "Installation in progress.")
            self.closed = True
            return self.snapshot()
        if operation == "respond":
            require(self.running and self.pending and data["token"] == self.pending["token"]
                    and type(data["continue"]) is bool, "This question is no longer pending.")
            # RespondToError may deliver the next signal before returning.
            self.pending = None
            self.aborting = not data["continue"]
            try:
                self.engine.respond(data["continue"])
            except Exception:
                # The reply may have been lost after delivery. Only Boss
                # can tell us which question is still pending.
                self.aborting = False
                self.refresh()
                if self.running:
                    raise ValueError("Could not confirm the response. Check the current question.") from None
            return self.snapshot()
        require(self.state in ("ready", "review", "new"), "Installation already submitted.")
        if operation == "rescan":
            self.discard()
            self.scan(True)
            return self.snapshot()
        require(self.scan_id and data["scan"] == self.scan_id, "Stale device list. Rescan.")
        if operation == "back":
            self.discard()
        elif operation == "commit":
            require(self.state == "review" and self.confirmation
                    and data["token"] == self.confirmation and data["approved"] is True,
                    "Review and confirm the current plan first.")
            self.confirmation = None
            try:
                self.engine.arm(self.review, self.fingerprint)
            except Exception:
                self.discard()
                raise
            self.state = "running"
            self.review = None
            try:
                self.engine.start(self)
            except Exception:
                # Start may have succeeded even when its reply was lost.
                if not self.task_path:
                    self.finish(False, "Cannot verify task start. Check /tmp/anaconda.log and /tmp/storage.log.")
                else:
                    self.refresh()
        else:
            require(self.state == "ready", "Discard the previous plan first.")
            if operation in ("unlock", "iscsi"):
                if operation == "unlock":
                    self.engine.planner.unlock(data["id"], data["password"], self.catalog)
                else:
                    self.engine.planner.attach(data)
                self.scan(operation == "iscsi")
            elif operation == "preview":
                try:
                    self.review = self.engine.preview(self.catalog, data)
                    self.fingerprint = self.engine.fingerprint(self.review)
                except TimeoutError:
                    raise
                except Exception:
                    self.discard()
                    raise
                self.confirmation = token()
                self.state = "review"
            else:
                raise ValueError("Unsupported request.")
        return self.snapshot()

    def progress(self, step, steps, message):
        current = (step, steps, message or self.message)
        if self.running and current != (self.step, self.steps, self.message):
            self.step, self.steps, self.message = current
            self.changed = True

    def question(self, message, kind):
        if not self.running:
            return
        if kind != "yesno" or not message.strip():
            self.pending = None
            self.failure(message or "Anaconda reported an error.")
            self.engine.respond(False)
        else:
            self.pending = dict(message=message, token=token())
        self.changed = True

    def failure(self, reason="Installation failed. Check /tmp/anaconda.log."):
        if self.state != "succeeded" and not self.problem:
            self.problem = reason
            self.changed = True

    def finish(self, success, reason=""):
        if not self.running:
            return
        self.contact_error = ""
        if not success or self.aborting or self.pending:
            self.failure(reason or "Installation did not complete.")
        self.state = "failed" if self.problem else "succeeded"
        self.pending = None
        self.changed = True
