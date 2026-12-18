"""Fedora 45 Live display entry point, loaded only by the DDE launcher."""
import os
from pathlib import Path

import meh.ui.text
from pyanaconda import startup_utils
from pyanaconda.core.configuration.anaconda import conf
from pyanaconda.core.threads import thread_manager
from pyanaconda.ui import UserInterface


def _record_error(message, details=""):
    """Expose a startup failure to the privileged launcher and logs."""
    text = str(message)
    if details:
        text += "\n" + str(details)
    try:
        Path("/run/fedora-dde-installer/startup-error").write_text(text[:8000] + "\n")
    except OSError:
        pass


class DesktopInterface(UserInterface):
    tty_num = 1
    meh_interface = meh.ui.text.TextIntf()

    def setup(self, data):
        from pyanaconda.core.constants import THREAD_PAYLOAD, THREAD_PAYLOAD_RESTART, THREAD_STORAGE
        from pyanaconda.payload.manager import payloadMgr

        try:
            # Wait only for the storage scan and payload setup this session uses.
            # Other startup threads, such as network/DHCP, must not hold up the
            # desktop installer or fail it when they report an error.
            for name in (THREAD_STORAGE, THREAD_PAYLOAD_RESTART, THREAD_PAYLOAD):
                thread_manager.wait(name)
            if not payloadMgr.report.is_valid():
                details = "\n".join(payloadMgr.report.error_messages)
                raise RuntimeError("Live payload initialization failed" + ("\n" + details if details else ""))
        except Exception as exc:
            _record_error("Anaconda Live initialization failed.", str(exc))
            raise

    def run(self):
        from dde_session.engine import Engine
        from dde_session.transport import serve
        from dde_session.transaction import Session

        try:
            result = serve(Session(Engine(self.payload)), int(os.environ["DDE_SESSION_UID"]))
        except Exception as exc:
            _record_error("Installer session failed.", str(exc))
            raise
        # SystemExit still runs Anaconda's exitHandler, including Runtime.Exit.
        raise SystemExit(result)

    def showError(self, message):
        _record_error(message)

    def showDetailedError(self, message, details, buttons=None):
        _record_error(message, details)
        return False

    def showYesNoQuestion(self, message):
        return False


def setup_display(anaconda, options):
    anaconda.display_mode = options.display_mode
    anaconda.interactive_mode = not options.noninteractive
    if (not options.liveinst or not anaconda.interactive_mode or conf.target.is_image
            or conf.target.is_directory or not os.environ.get("DDE_SESSION_UID")):
        message = "Expected an interactive Anaconda Live session"
        _record_error(message)
        raise RuntimeError(message)
    anaconda.log_display_mode()
    startup_utils.check_memory(anaconda, options)
    anaconda._intf = DesktopInterface(None, anaconda.payload)
