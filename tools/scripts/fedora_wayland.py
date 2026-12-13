#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Connect the privileged installer to the active Treeland Wayland session."""

import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import time


# Linux socket diagnostics (linux/sock_diag.h and linux/unix_diag.h).
NETLINK_SOCK_DIAG = 4
SOCK_DIAG_BY_FAMILY = 20
NLM_F_REQUEST = 1
UDIAG_SHOW_PEER = 4
UNIX_DIAG_PEER = 2
ALL_STATES = 0xFFFFFFFF
NO_COOKIE = 0xFFFFFFFF
NETLINK_HEADER = struct.Struct("=IHHII")
UNIX_DIAG_REQUEST = struct.Struct("=BBHIIIII")
UNIX_DIAG_MESSAGE = struct.Struct("=BBBBIII")
ATTRIBUTE_HEADER = struct.Struct("=HH")

RUNTIME_DIR = "/run/fedora-dde-installer"
NAMESPACE_SCRIPT = "/usr/share/fedora-dde-installer/tools/scripts/fedora_namespace.py"


def query(*args):
    return subprocess.run(args, check=True, capture_output=True, text=True, timeout=5).stdout.strip()


def session_socket(uid):
    session = query("/usr/bin/loginctl", "show-user", str(uid), "--property=Display", "--value")
    if not session:
        raise RuntimeError("No desktop session was found for the installer user.")

    properties = dict(line.split("=", 1) for line in query(
        "/usr/bin/loginctl", "show-session", session,
        "-p", "User", "-p", "Type", "-p", "Class", "-p", "Active", "-p", "Remote"
    ).splitlines())
    expected = {"User": str(uid), "Type": "wayland", "Class": "user", "Active": "yes", "Remote": "no"}
    if properties != expected:
        raise RuntimeError("Start the installer from an active local Treeland Wayland session.")
    return f"/run/user/{uid}/treeland.socket"


def peer_inode(diag, inode):
    request = UNIX_DIAG_REQUEST.pack(socket.AF_UNIX, 0, 0, ALL_STATES, inode,
                                     UDIAG_SHOW_PEER, NO_COOKIE, NO_COOKIE)
    diag.sendto(NETLINK_HEADER.pack(NETLINK_HEADER.size + len(request),
                                    SOCK_DIAG_BY_FAMILY, NLM_F_REQUEST, 1, 0) + request, (0, 0))
    reply, sender = diag.recvfrom(4096)
    offset = NETLINK_HEADER.size + UNIX_DIAG_MESSAGE.size
    if sender != (0, 0) or len(reply) < offset:
        raise RuntimeError("Cannot identify the Wayland socket peer.")
    length, message_type, _, sequence, _ = NETLINK_HEADER.unpack_from(reply)
    family, _, _, _, reply_inode, _, _ = UNIX_DIAG_MESSAGE.unpack_from(reply, NETLINK_HEADER.size)
    if (message_type != SOCK_DIAG_BY_FAMILY or sequence != 1 or family != socket.AF_UNIX
            or reply_inode != inode or not offset <= length <= len(reply)):
        raise RuntimeError("Cannot identify the Wayland socket peer.")

    while offset + ATTRIBUTE_HEADER.size <= length:
        size, kind = ATTRIBUTE_HEADER.unpack_from(reply, offset)
        if size < ATTRIBUTE_HEADER.size or offset + size > length:
            raise RuntimeError("Invalid Wayland socket diagnostic attribute.")
        if kind == UNIX_DIAG_PEER and size == ATTRIBUTE_HEADER.size + 4:
            return struct.unpack_from("=I", reply, offset + ATTRIBUTE_HEADER.size)[0]
        offset += (size + 3) & ~3
    return None


def verify_compositor(display, compositor_pid):
    # The listening socket is created by the user's systemd instance and
    # passed to Treeland. Check the accepted connection, not the listener UID.
    descriptors = Path(f"/proc/{compositor_pid}/fd")
    inode = os.fstat(display.fileno()).st_ino
    deadline = time.monotonic() + 2
    with socket.socket(socket.AF_NETLINK, socket.SOCK_RAW, NETLINK_SOCK_DIAG) as diag:
        diag.settimeout(1)
        while time.monotonic() < deadline:
            peer = peer_inode(diag, inode)
            if peer:
                for fd in descriptors.iterdir():
                    try:
                        if os.readlink(fd) == f"socket:[{peer}]":
                            return
                    except FileNotFoundError:
                        continue
            time.sleep(0.05)
    raise RuntimeError("The Wayland connection was not accepted by the Treeland service.")


def main():
    try:
        caller = os.environ.get("PKEXEC_UID") or os.environ.get("SUDO_UID", "")
        if os.geteuid() != 0 or len(sys.argv) != 1 or not caller.isdecimal() or int(caller) == 0:
            raise RuntimeError("Open the installer from the Live desktop.")

        address = session_socket(int(caller))
        compositor_pid = int(query("/usr/bin/systemctl", "--system", "show", "treeland.service",
                                   "--property=MainPID", "--value"))
        if compositor_pid <= 1:
            raise RuntimeError("The Treeland service is not running.")

        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as display:
            display.settimeout(3)
            display.connect(address)
            verify_compositor(display, compositor_pid)
            display.settimeout(None)
            os.set_inheritable(display.fileno(), True)

            # Hand off the verified connection without resolving the user's
            # socket path a second time or inheriting display/plugin overrides.
            env = {key: value for key, value in os.environ.items()
                   if key in {"LANG", "LANGUAGE", "TERM"} or key.startswith(("LC_", "DI_"))}
            env.update(PATH="/usr/sbin:/usr/bin:/sbin:/bin", HOME="/root", XDG_RUNTIME_DIR=RUNTIME_DIR,
                       QT_QPA_PLATFORM="wayland", WAYLAND_SOCKET=str(display.fileno()))
            os.execve("/usr/bin/python3",
                      ["/usr/bin/python3", "-I", NAMESPACE_SCRIPT, "--exec", "/usr/bin/fedora-dde-installer"], env)
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        print(f"Fedora Remix DDE Installer: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
