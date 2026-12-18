"""Compare identical inputs in separate unmodified and private RPM interpreters."""
import json
import os
from pathlib import Path
import subprocess
import sys


def configure_fedora():
    """Mirror the profile and Live system type selected by engine/session."""
    from pyanaconda.core.configuration import anaconda
    from pyanaconda.core.configuration.system import SystemType
    if os.environ.get("ANACONDA_CONFIG_TMP"):
        anaconda.ANACONDA_CONFIG_DIR = str(Path(os.environ["ANACONDA_CONFIG_TMP"]).parent)
    anaconda.conf.set_from_profile("fedora")
    anaconda.conf.system._set_option("type", SystemType.LIVE_OS.value)


def trace(target, paths, which):
    here = Path(__file__).resolve().parent
    args = {"storage": ["planning.py", which], "queue": ["queue_trace.py"],
            "boot": ["anaconda45.py", "-k", "real_blivet_stage2"]}[target]
    command = [sys.executable, "-B", str(here / args[0]), *args[1:]]
    streams = subprocess.check_output(command, text=True, env=dict(os.environ, PYTHONPATH=os.pathsep.join(paths)))
    output = streams.splitlines()
    if target == "queue":
        return [json.loads(line) for line in output]
    if target == "storage" and which == "remix":
        for kind, expected in (("advanced", 12), ("existing", 11), ("shrink", 1), ("multi", 12)):
            runs = [line for line in output if line.startswith(kind + " ")]
            if len(runs) != expected:
                raise SystemExit(f"Missing {kind} partitioning runs")
            print("\n".join(runs))
    return sorted(line for line in output if line.startswith("layout " if target == "storage" else "stage2 "))


def compare(target, overlay_path, source=""):
    overlay = Path(overlay_path).resolve()
    base = [s for s in os.environ.get("PYTHONPATH", "").split(os.pathsep)
            if s and Path(s).resolve() != overlay]
    if source:
        base.insert(0, str(Path(source).resolve().parent))
    base.insert(0, str(Path(__file__).resolve().parent.parent / "engine"))
    official = trace(target, base, "official")
    desktop = trace(target, [str(overlay)] + base, "remix")
    if target == "queue":
        assert len(official) == len(desktop) == 2
        for enabled, (original, actual) in enumerate(zip(official, desktop)):
            assert ("SUBSCRIPTION.InstallWithTasks" in original) == bool(enabled)
            assert "Network configuration" in original
            expected = original.copy()
            index = expected.index("Copy installation logs")
            expected[index:index] = ["Verify graphical default target", "Remove DDE Live packages"]
            assert actual == expected, (original, actual)
            print("queue", json.dumps(actual))
        return
    count = 64 if target == "storage" else 18
    if len(set(official)) != count or desktop != official:
        raise SystemExit("Anaconda partitioning drift\n" + "\n".join(sorted(set(official) ^ set(desktop))))
    if target == "storage":
        for line in desktop:
            name, result = json.loads(line.removeprefix("layout "))
            print("layout", *name, "rejected" if "errors" in result else "accepted")
    else:
        print("\n".join(desktop))


if __name__ == "__main__":
    compare(*sys.argv[1:])
