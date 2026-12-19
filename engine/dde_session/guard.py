"""A one-use acknowledgement for the applied model, never an executable plan."""
import hashlib
import json
import os
from pathlib import Path
import stat

RUNTIME = Path("/run/fedora-dde-installer")
RECEIPT = RUNTIME / "confirmed"


def digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":"),
                                     allow_nan=False).encode()).hexdigest()


def identity(path):
    """Use the kernel generation, partition bounds, and udev filesystem/table identities."""
    st = os.stat(path)
    if not stat.S_ISBLK(st.st_mode):
        raise ValueError("Target device disappeared. Rescan storage.")
    number = f"{os.major(st.st_rdev)}:{os.minor(st.st_rdev)}"
    base = (Path("/sys/dev/block") / number).resolve(strict=True)
    disk = base.parent if (base / "partition").exists() else base
    data = [number, str(base), (disk / "diskseq").read_text().strip()]
    for key in ("size", "ro", "start", "partition", "queue/logical_block_size", "dm/uuid"):
        info = base / key
        if info.is_file():
            data.append((key, info.read_text().strip()))
    udev = Path("/run/udev/data") / ("b" + number)
    fields = ("E:ID_SERIAL=", "E:ID_WWN=", "E:ID_PART_TABLE_UUID=", "E:ID_PART_ENTRY_",
              "E:ID_FS_UUID=", "E:ID_FS_TYPE=", "E:DM_UUID=")
    if udev.is_file():
        data.extend(sorted(line for line in udev.read_text().splitlines() if line.startswith(fields)))
    # Detect additions/deletions on an already selected disk as well as replacement.
    if base == disk:
        data.extend(sorted(p.parent.name for p in disk.glob("*/partition")))
    return digest(data)


def stamp(paths):
    return {p: identity(p) for p in sorted(set(paths))}


def action_fields(item):
    return [item.action_type, item.object_type, item.device_id, item.device_name, item.attrs]


def layout(mounts, nodes):
    """Include final geometry, boot destination, swaps and options in the one-use review."""
    return {"mounts": mounts, "devices": sorted(nodes, key=lambda n: n["id"])}


def authorize(actions, mounts, devices, receipt=RECEIPT):
    payload = {"model": digest([actions, mounts]), "devices": devices}
    # The receipt contains no credentials and is readable only by this runtime.
    with receipt.open("x", encoding="utf-8") as stream:
        os.fchmod(stream.fileno(), 0o600)
        json.dump(payload, stream)
        stream.flush()
        os.fsync(stream.fileno())


def verify(actions, mounts, receipt=RECEIPT, probe=stamp):
    data = json.loads(receipt.read_text())
    receipt.unlink()
    if not data["devices"] or data["model"] != digest([actions, mounts]):
        raise RuntimeError("The reviewed storage actions have changed. Installation stopped.")
    if probe(data["devices"]) != data["devices"]:
        raise RuntimeError("Storage devices changed after confirmation. Installation stopped.")


def consume(storage):
    """Called inside the Storage module immediately before teardown and do_it."""
    from pyanaconda.modules.storage.devicetree.viewer import DeviceTreeViewer

    class AppliedTree(DeviceTreeViewer):
        @property
        def storage(self):
            return storage

    tree = AppliedTree()
    nodes = [node_data(tree.get_device_data(k), tree.get_format_data(k)) for k in tree.get_devices()]
    verify([action_fields(a) for a in tree.get_actions()], layout(tree.get_mount_points(), nodes))


def node_data(d, f):
    if "existing" not in d.attrs or "stage1" not in d.attrs:
        raise RuntimeError("Incorrect Anaconda Storage build")
    return dict(id=d.device_id, name=d.name, type=d.type, path=d.path, disk=d.is_disk,
                parents=d.parents, children=sorted(d.children),
                disks=d.attrs.get("disks", "").split(",") if d.attrs.get("disks") else [],
                protected=d.protected, existing=d.attrs["existing"] == "True",
                encrypted=d.attrs.get("encrypted") == "True", bytes=str(d.size),
                options=d.attrs.get("options", ""), stage1=d.attrs.get("stage1") == "True",
                swap=d.attrs.get("swap") == "True", start=d.attrs.get("start"), end=d.attrs.get("end"),
                model=d.attrs.get("model", d.description), serial=d.attrs.get("serial", ""),
                wwn=d.attrs.get("wwn", ""), fs=f.type, uuid=f.attrs.get("uuid", ""),
                label=f.attrs.get("label", ""), pttype=d.attrs.get("pttype", ""))
