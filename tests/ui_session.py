"""Unprivileged peer for the Qt/Anaconda round trip. No Live startup or storage I/O."""
from contextlib import contextmanager
import os
import sys
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

from anaconda45 import manual_fixture, settings_fixture
from kernel_fixture import filesystem_drivers
from dde_session import capacity, guard
from dde_session.engine import Engine
from dde_session.transaction import Session
from dde_session.transport import serve


class MemoryEngine(Engine):
    def __init__(self, planner, settings, catalog, scenario):
        self.planner = planner
        self.settings = settings
        self.planner.boot.DetectWindows = lambda: False
        self.catalog = catalog
        self.boss = SimpleNamespace(InstallationStatus="not_started", ActiveInstallationTask="")
        self.scenario = scenario
        self.started = self.recovered = self.scans = self.attempts = 0

    def source(self):
        return dict(required=str(5 * 1024**3), image="memory-image", identity="fixture")

    def scan(self, rescan):
        self.scans += 1
        if self.scenario == "scan-retry" and not rescan:
            raise ValueError("Simulated scan failure")
        catalog = dict(capacity=capacity.policy(), efi=False, iscsi=False, systems=[],
                       types=["PARTITION"], schemes=["PLAIN"], rootBootSchemes=["PLAIN"], encryptedBoot=False)
        catalog.update(self.catalog)
        return dict(**catalog, source=self.source(),
                    settings=dict(**self.settings.options, language="zh_CN.UTF-8", timezone="Asia/Shanghai",
                                  hostname="desktop", interfaces=["fixture-nic"], ntp=False))

    def arm(self, review, fingerprint):
        self.attempts += 1
        if self.scenario == "stale-preview" and self.attempts == 1:
            self.planner.boot.KeepBootOrder = not self.planner.boot.KeepBootOrder
        super().arm(review, fingerprint)

    def recover(self, session):
        self.recovered += 1
        super().recover(session)

    def start(self, session):
        if self.scenario == "start-failure":
            raise RuntimeError("Simulated start failure")
        self.started += 1
        self.session = session
        self.task = SimpleNamespace(IsRunning=True, Progress=(1, "Resumed simulation"), Steps=2)
        self.boss.PendingErrorType = ""
        self.boss.ActiveInstallationTask = session.task_path = "/memory"
        session.progress(1, 2, "Simulation")
        session.question("Continue simulation?", "yesno")

    def respond(self, answer):
        self.session.finish(answer, "Simulated refusal")


@contextmanager
def storage_fixture(scenario):
    if scenario.startswith("auto-"):
        from planning import simulation
        with simulation() as (service, planner):
            yield planner, planner.scan()
            points = service.storage.mountpoints
            assert "/boot/efi" in points and "/home" in points
            assert ("/boot" in points) == points["/"].encrypted == (scenario == "auto-crypt")
            assert len(service.created_partitioning) == 1
    else:
        with filesystem_drivers(), manual_fixture() as (planner, catalog, _, root, events):
            yield planner, catalog
            assert events.count("apply") == 1 + (scenario == "stale-preview")
            assert root.format.mountpoint == "/"


def main(directory, scenario):
    with storage_fixture(scenario) as (planner, catalog), settings_fixture() as settings, \
            patch.object(guard, "authorize") as authorize:
        engine = MemoryEngine(planner, settings, catalog, scenario)
        code = serve(Session(engine), os.getuid(), directory)
        authorize.assert_called_once()
        expected = (1 + (scenario == "scan-retry"), 1 + (scenario == "stale-preview"),
                    int(scenario != "start-failure"), int(scenario == "reconnect"))
        counts = (engine.scans, engine.attempts, engine.started, engine.recovered)
        if counts != expected:
            raise AssertionError((counts, expected))
        # Match engine/session: the client can observe EOF before cleanup
        # completes, but may never observe a partially written status file.
        status = directory / "exit.tmp"
        status.write_text(str(code))
        status.replace(directory / "exit-status")
        print("simulation", scenario, "authorized", authorize.call_count, "started", engine.started,
              "recovered", engine.recovered, "exit", code)


if __name__ == "__main__":
    main(Path(sys.argv[1]), sys.argv[2])
