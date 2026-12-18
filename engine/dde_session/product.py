"""Live-only policy applied once by the Anaconda final task queue."""
import os
from pathlib import Path

LIVE_PACKAGES = ("fedora-dde-installer",)
GRAPHICAL_TARGETS = (
    "/usr/lib/systemd/system/graphical.target",
    "/lib/systemd/system/graphical.target",
)


def verify_graphical_default_target(sysroot):
    """Fail installation if Anaconda selected a non-graphical default target."""
    root = Path(sysroot).resolve(strict=True)
    if root == Path("/"):
        raise RuntimeError("Invalid target for graphical default target verification")
    link = root / "etc/systemd/system/default.target"
    if not link.is_symlink():
        raise RuntimeError("Installed system has no systemd default.target symlink")
    target = os.readlink(link)
    if target.startswith("/"):
        resolved = os.path.normpath(target)
    else:
        resolved = os.path.normpath("/etc/systemd/system/" + target)
    if resolved not in GRAPHICAL_TARGETS:
        raise RuntimeError(f"Installed system default target is {target!r}, expected graphical.target")
    if not any((root / path.lstrip("/")).exists() for path in GRAPHICAL_TARGETS):
        raise RuntimeError("Installed system is missing the graphical.target unit")


def remove_live_packages(sysroot):
    from pyanaconda.core.util import execWithRedirect
    root = Path(sysroot).resolve(strict=True)
    if root == Path("/") or not (root / "usr/bin/rpm").is_file():
        raise RuntimeError("Invalid target for Live package removal")
    if execWithRedirect("rpm", ["--erase", *LIVE_PACKAGES], root=str(root)):
        raise RuntimeError("Failed to remove Live installer from target")
    if (root / "usr/bin/fedora-dde-installer-launch").exists():
        raise RuntimeError("Live launcher remained on the installed system")
