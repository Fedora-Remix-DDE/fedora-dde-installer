"""Run the Fedora Boss queue, intercepting every local callback and remote task."""
from contextlib import ExitStack
import json
from types import SimpleNamespace
from unittest.mock import patch

from compare_reference import configure_fedora
from pyanaconda.errors import errorHandler
from pyanaconda.modules.boss import installation as boss


class Service:
    ActivePayload = "/live"
    Type = "LIVE_OS"

    def __init__(self, name):
        self.name = name

    def get_proxy(self, path=None):
        if isinstance(path, str) and path.startswith("/fixture/"):
            return SimpleNamespace(Name=path.removeprefix("/fixture/"))
        return self

    def IsRequested(self, _kind):
        return False

    def __getattr__(self, name):
        task = "/fixture/" + self.name + "." + name
        if name.endswith("WithTasks"):
            return lambda *args: [task]
        if name.endswith("WithTask"):
            return lambda *args: task
        raise AttributeError(name)


class Interrupted(Exception):
    pass


def execute(subscription, expected=None, stop=None):
    trace = []

    def intercept(task):
        trace.append(task.name)
        if len(trace) == stop:
            raise Interrupted()

    previous_ui = errorHandler.ui
    with ExitStack() as stack:
        use = stack.enter_context
        use(patch.object(boss.Task, "_run", intercept))
        use(patch.object(boss.DBusTask, "_run", intercept))
        use(patch.object(boss, "is_service_installed", return_value=True))
        use(patch.object(boss, "is_module_available", lambda module: subscription or module is not boss.SUBSCRIPTION))
        for name in ("STORAGE", "PAYLOADS", "SECURITY", "RUNTIME", "LOCALIZATION", "NETWORK",
                     "TIMEZONE", "USERS", "SERVICES", "SUBSCRIPTION"):
            use(patch.object(boss, name, Service(name)))
        manager = SimpleNamespace(collect_install_system_tasks=lambda: [],
                                  collect_configure_runtime_tasks=lambda: [])
        task = boss.RunInstallationTask(manager)
        try:
            task.run()
        except Interrupted:
            assert stop and trace == expected[:stop]
        else:
            assert stop is None and len(trace) == task.steps
    assert errorHandler.ui is previous_ui
    return trace


if __name__ == "__main__":
    configure_fedora()
    for enabled in (False, True):
        order = execute(enabled)
        for step in range(1, len(order) + 1):
            execute(enabled, order, step)
        print(json.dumps(order))
