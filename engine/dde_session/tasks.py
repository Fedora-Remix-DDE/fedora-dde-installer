"""Bound synchronous preparation work. Boss installation tasks use signals."""
from time import monotonic

from pyanaconda.modules.common.task import sync_run_task


def run_preparation_task(task):
    deadline = monotonic() + 300

    def check_deadline(_task):
        if monotonic() > deadline:
            raise TimeoutError("Anaconda preparation task exceeded five minutes.")

    sync_run_task(task, callback=check_deadline)
    return task
