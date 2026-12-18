"""Single local desktop client. Commands are serialized on the Anaconda UI thread."""
import json
import logging
import os
import select
import socket
import struct
import time

from gi.repository import GLib

from .guard import RECEIPT, RUNTIME

LIMIT = 256 * 1024
log = logging.getLogger(__name__)


def reply(stream, message):
    stream.sendall(json.dumps(message, ensure_ascii=False, allow_nan=False).encode() + b"\n")


def dispatch(session, function, *args):
    try:
        return function(*args)
    except TimeoutError:
        if session.running:
            session.failure("Lost contact with the installation task. Do not retry installation.")
            return session.snapshot()
        # There may still be a task operating on the draft. Never reuse it.
        session.state = "failed"
        session.failure("Timed out waiting for Anaconda. Close the session and inspect /tmp/anaconda.log.")
        return session.snapshot()
    except Exception as exc:
        # Never echo the request, failed marshaling arguments or traceback to clients.
        error = "Anaconda cannot complete this request. Check /tmp/anaconda.log."
        if isinstance(exc, ValueError) or type(exc).__module__.startswith("pyanaconda.modules.common.errors"):
            error = str(exc)[:2048]
        return dict(session.snapshot(), error=error)


def serve(session, uid, directory=RUNTIME):
    path = directory / "session.sock"
    context = GLib.MainContext.default()
    client = None
    deadline = time.monotonic() + 180
    next_check = 0
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as listener:
        listener.bind(str(path))
        path.chmod(0o600)
        os.chown(path, uid, -1)
        listener.listen(1)
        try:
            # engine/session distinguishes a session that opened from an
            # Anaconda process that failed before reaching the interface.
            (directory / "session-ready").write_text("ready\n")
        except OSError:
            pass
        try:
            while not session.closed:
                while context.pending():
                    try:
                        context.iteration(False)
                    except Exception:
                        log.exception("Anaconda D-Bus callback failed")
                        if session.running:
                            session.contact_error = ("Anaconda signal handling failed. "
                                                     "Waiting for the installation task.")
                            session.changed = True
                now = time.monotonic()
                if not session.running:
                    next_check = 0
                    if not client and now > deadline:
                        break
                else:
                    # Stopped or ErrorRaised can be missed while disconnected.
                    # Keep the same installation task, with no time limit on it.
                    deadline = now + 180
                    if not next_check:
                        next_check = now + 5
                    elif now >= next_check:
                        session.refresh()
                        next_check = now + 5
                readable, _, _ = select.select([client or listener], [], [], .1)
                try:
                    if listener in readable:
                        peer, _ = listener.accept()
                        _, owner, _ = struct.unpack("3i", peer.getsockopt(socket.SOL_SOCKET,
                                                                         socket.SO_PEERCRED, 12))
                        if owner != uid:
                            peer.close()
                            continue
                        client = peer
                        client.settimeout(5)
                        buffer = b""
                        reply(client, dispatch(session, session.connect))
                    elif client in readable:
                        chunk = client.recv(16384)
                        if not chunk:
                            raise ConnectionError
                        buffer += chunk
                        if len(buffer) > LIMIT:
                            raise ConnectionError
                        while b"\n" in buffer and not session.closed:
                            line, buffer = buffer.split(b"\n", 1)
                            reply(client, dispatch(session, session.request, json.loads(line)))
                            del line
                    elif client and session.changed:
                        reply(client, session.snapshot())
                except (OSError, ValueError, RecursionError):
                    if client:
                        client.close()
                        client = None
                        deadline = time.monotonic() + 180
        finally:
            if client:
                client.close()
            path.unlink(missing_ok=True)
            (directory / RECEIPT.name).unlink(missing_ok=True)
    return {"succeeded": 0, "failed": 1}.get(session.state, 2)
