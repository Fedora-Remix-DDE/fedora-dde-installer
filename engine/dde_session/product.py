"""Live-only policy applied once by the Anaconda final task queue."""
from pathlib import Path

LIVE_PACKAGES = ("fedora-dde-installer",)


def remove_live_packages(sysroot):
    from pyanaconda.core.util import execWithRedirect
    root = Path(sysroot).resolve(strict=True)
    if root == Path("/") or not (root / "usr/bin/rpm").is_file():
        raise RuntimeError("Invalid target for Live package removal")
    if execWithRedirect("rpm", ["--erase", *LIVE_PACKAGES], root=str(root)):
        raise RuntimeError("Failed to remove Live installer from target")
    if (root / "usr/bin/fedora-dde-installer-launch").exists():
        raise RuntimeError("Live launcher remained on the installed system")
