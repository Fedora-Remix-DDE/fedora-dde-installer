"""Fedora 45 Live display entry point, loaded only by the DDE launcher."""
import os

import meh.ui.text
from pyanaconda import startup_utils
from pyanaconda.core.configuration.anaconda import conf
from pyanaconda.core.threads import thread_manager
from pyanaconda.ui import UserInterface


class DesktopInterface(UserInterface):
    tty_num = 1
    meh_interface = meh.ui.text.TextIntf()

    def setup(self, data):
        from pyanaconda.payload.manager import payloadMgr
        thread_manager.wait_all()
        if not payloadMgr.report.is_valid():
            raise RuntimeError("Live payload initialization failed")

    def run(self):
        from dde_session.engine import Engine
        from dde_session.transport import serve
        from dde_session.transaction import Session

        result = serve(Session(Engine(self.payload)), int(os.environ["DDE_SESSION_UID"]))
        # SystemExit still runs Anaconda's exitHandler, including Runtime.Exit.
        raise SystemExit(result)

    def showError(self, message):
        raise RuntimeError(message)

    def showDetailedError(self, message, details, buttons=None):
        raise RuntimeError(message)

    def showYesNoQuestion(self, message):
        return False


def setup_display(anaconda, options):
    if (not options.liveinst or not anaconda.interactive_mode or conf.target.is_image
            or conf.target.is_directory or not os.environ.get("DDE_SESSION_UID")):
        raise RuntimeError("Expected an interactive Anaconda Live session")
    anaconda.log_display_mode()
    startup_utils.check_memory(anaconda, options)
    anaconda._intf = DesktopInterface(None, anaconda.payload)
