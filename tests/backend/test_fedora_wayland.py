"""Tests for attaching the installer to the active Treeland session."""

import os
from pathlib import Path
import socket
import sys
import unittest
from unittest import mock


sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/scripts"))
import fedora_wayland as wayland


class WaylandLaunchTests(unittest.TestCase):
    session = "User=1000\nType=wayland\nClass=user\nActive=yes\nRemote=no"

    def test_active_local_session_selects_the_treeland_socket(self):
        with mock.patch.object(wayland, "query", side_effect=["3", self.session]) as query:
            self.assertEqual(wayland.session_socket(1000), "/run/user/1000/treeland.socket")
        self.assertEqual(query.call_args.args, (
            "/usr/bin/loginctl", "show-session", "3",
            "-p", "User", "-p", "Type", "-p", "Class", "-p", "Active", "-p", "Remote",
        ))

    def test_x11_remote_inactive_and_other_users_sessions_are_rejected(self):
        for field, replacement in (("Type=wayland", "Type=x11"), ("Remote=no", "Remote=yes"),
                                   ("Active=yes", "Active=no"), ("User=1000", "User=1010")):
            with self.subTest(replacement=replacement), mock.patch.object(
                    wayland, "query", side_effect=["3", self.session.replace(field, replacement)]):
                with self.assertRaisesRegex(RuntimeError, "active local Treeland Wayland session"):
                    wayland.session_socket(1000)

    def test_socket_diagnostics_identify_the_actual_connected_peer(self):
        client, server = socket.socketpair()
        with client, server:
            wayland.verify_compositor(client, os.getpid())

    def test_socket_without_a_peer_in_the_compositor_is_rejected(self):
        client, server = socket.socketpair()
        with client, server, mock.patch.object(Path, "iterdir", return_value=iter(())), \
                mock.patch.object(wayland.time, "monotonic", side_effect=[0, 0, 3]), \
                mock.patch.object(wayland.time, "sleep"):
            with self.assertRaisesRegex(RuntimeError, "not accepted by the Treeland service"):
                wayland.verify_compositor(client, os.getpid())


if __name__ == "__main__":
    unittest.main()
