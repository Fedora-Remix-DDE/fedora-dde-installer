"""One Live payload, one applied partitioning and one Boss task per session."""
import os

from pyanaconda.core.dbus import DBus
from pyanaconda.modules.common.constants.services import BOSS, PAYLOADS

from . import guard
from .scope import flag, require
from .settings import Settings, check_password
from .storage import Planner


class Engine:
    def __init__(self, payload):
        self.planner = Planner(payload)
        self.settings = Settings()
        self.boss = BOSS.get_proxy()
        self.task = None

    def source(self):
        path = PAYLOADS.get_proxy().ActivePayload
        require(path, "Missing Live payload.")
        payload = PAYLOADS.get_proxy(path)
        sources = payload.Sources
        require(payload.Type == "LIVE_OS" and len(sources) == 1, "Expected a Live OS image.")
        src = PAYLOADS.get_proxy(sources[0])
        require(src.Type == "LIVE_OS_IMAGE", "Expected a Live OS image source.")
        image = src.ImagePath
        require(image and os.access(image, os.R_OK), "Cannot read the Live OS image.")
        required = int(self.planner.payload.space_required.get_bytes())
        require(required > 0, "Missing Live image size.")
        return dict(payload=path, image=image, identity=guard.identity(image),
                    required=str(required))

    def scan(self, rescan):
        require(self.boss.InstallationStatus == "not_started" and not self.boss.ActiveInstallationTask,
                "Previous installation detected. Check Anaconda logs before restarting the Live system.")
        return dict(**self.planner.scan(rescan), source=self.source(), settings=self.settings.choices())

    def preview(self, catalog, data):
        require(catalog["source"] == self.source(), "Live source changed. Rescan.")
        warnings = []
        layout = data["layout"]
        if flag(layout, "encrypt") or any(flag(r, "encrypt") for r in layout.get("rows", [])):
            check_password("", layout["passphrase"], "luks", warnings)
        # Validate settings without touching Anaconda's modules. Plan storage
        # first, then apply settings atomically; a failed preview leaves neither
        # partial system settings nor a changed configuration behind.
        prepared = self.settings.prepare(data["settings"], not self.planner.boot.DetectWindows(), warnings)
        model, keep = self.planner.plan(catalog, layout, warnings)
        current = self.settings.apply(prepared)
        return dict(model=model, preserved=keep, settings=current, warnings=warnings,
                    source=catalog["source"], mode=layout["mode"])

    def fingerprint(self, review):
        return guard.digest([review, self.settings.fingerprint()])

    def arm(self, review, fingerprint):
        require(self.boss.InstallationStatus == "not_started" and not self.boss.ActiveInstallationTask,
                "An installation task already exists.")
        model = self.planner.applied()
        require(self.fingerprint(review) == fingerprint and self.source() == review["source"]
                and model == review["model"], "Configuration changed. Review the new plan.")
        identities = dict(self.planner.identities)
        identities[review["source"]["image"]] = review["source"]["identity"]
        guard.authorize(model["actions"], guard.layout(model["mounts"], model["devices"]), identities)

    def start(self, session):
        paths = self.boss.InstallWithTasks()
        require(len(paths) == 1, "No unique installation task.")
        self.task = DBus.get_proxy(BOSS.service_name, paths[0])
        task = self.task
        task.ProgressChanged.connect(lambda step, msg: session.progress(step, task.Steps, msg))
        task.ErrorRaised.connect(session.question)
        task.Failed.connect(session.failure)
        task.Stopped.connect(lambda: self.finish(session))
        require(not task.IsRunning and self.boss.InstallationStatus == "not_started",
                "Installation already started.")
        session.task_path = paths[0]
        task.Start()

    def finish(self, session):
        if not session.running:
            return
        try:
            self.task.Finish()
            success = (not self.task.IsRunning and self.boss.InstallationStatus == "succeeded"
                       and not guard.RECEIPT.exists())
        except Exception:
            success = False
        reason = ""
        if not success:
            try:
                reason = self.boss.PendingErrorMessage
            except Exception:
                reason = "Cannot verify Anaconda's final status. Check /tmp/anaconda.log."
        session.finish(success, reason)

    def respond(self, answer):
        self.task.RespondToError(answer)

    def recover(self, session):
        if self.task is None or not session.running:
            return
        if not self.task.IsRunning:
            self.finish(session)
        elif self.boss.ActiveInstallationTask != session.task_path:
            # The task can stop between the two bus calls.
            if not self.task.IsRunning:
                self.finish(session)
            else:
                session.failure("Lost the original installation task.")
        else:
            kind = self.boss.PendingErrorType
            if kind and not session.pending and not (kind == "yesno" and session.aborting):
                session.question(self.boss.PendingErrorMessage, kind)
            elif not kind:
                session.progress(*self._progress())

    def _progress(self):
        step, text = self.task.Progress
        return step, self.task.Steps, text
