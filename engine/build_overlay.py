"""Build a private Anaconda overlay from the versioned Fedora RPM at package build time."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sysconfig

HERE = Path(__file__).resolve().parent


def build(source, destination):
    package = destination / "pyanaconda"
    if not (source / "display.py").is_file():
        raise SystemExit("Install the matching anaconda-core build dependency or set ANACONDA_SOURCE")
    if '__build_time_version__ = "45.30-1.fc45"' not in (source / "version.py").read_text():
        raise SystemExit("The DDE interface requires Fedora anaconda-core 45.30-1.fc45")
    if package.exists():
        raise SystemExit("Use an empty staging directory for the overlay")
    package.mkdir(parents=True)
    shutil.copyfile(HERE / "f45/display.py", package / "display.py")
    for patch in sorted((HERE / "f45").glob("*.patch")):
        for line in patch.read_text().splitlines():
            if not line.startswith("--- a/"):
                continue
            relative = Path(line[6:])
            target = package / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source / relative, target)
        subprocess.run(["patch", "--batch", "--forward", "--fuzz=0", "-p1",
                        "-i", str(patch)], cwd=package, check=True)
    # Leave all unrelated modules, resources and binaries owned by anaconda-core.
    for directory in [package, *[d for d in package.rglob("*") if d.is_dir()]]:
        original = source / directory.relative_to(package) / "__init__.py"
        init = "from pkgutil import extend_path\n__path__ = extend_path(__path__, __name__)\n"
        (directory / "__init__.py").write_text(init + original.read_text())
    for file in package.rglob("*.py"):
        compile(file.read_text(), str(file), "exec")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("destination", type=Path)
    parser.add_argument("--source", type=Path,
                        default=Path(sysconfig.get_path("platlib")) / "pyanaconda")
    args = parser.parse_args()
    build(args.source, args.destination)
