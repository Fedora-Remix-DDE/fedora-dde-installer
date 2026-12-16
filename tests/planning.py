"""Run the actual F45 Storage service on a sparse regular file, without a system bus."""
from contextlib import contextmanager, ExitStack
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace as Obj
from unittest.mock import patch

from blivet import arch, udev
from blivet.devices import DiskDevice, PartitionDevice
from blivet.devicetree import DeviceTree
from blivet.flags import flags
from blivet.formats import get_format
from blivet.size import Size
from blivet.static_data.lvm_info import lvs_info, pvs_info
from pykickstart import constants as ks
from pyanaconda.core import constants as ac
from pyanaconda.modules.storage.partitioning.automatic.automatic_partitioning import AutomaticPartitioningTask
from pyanaconda.modules.storage.partitioning.validate import StorageValidateTask
from pyanaconda.modules.common.constants.services import NETWORK
from pyanaconda.modules.common.containers import DeviceTreeContainer, PartitioningContainer, TaskContainer
from pyanaconda.modules.common.structures.partitioning import PartitioningRequest
from pyanaconda.modules.storage import storage as official
from pyanaconda.modules.storage.devicetree.root import Root
from pyanaconda.modules.storage.bootloader.bootloader_interface import BootloaderInterface
from pyanaconda.modules.storage.bootloader.efi import EFIGRUB
from pyanaconda.modules.storage.bootloader.grub2 import GRUB2
from pyanaconda.modules.storage.devicetree.model import InstallerStorage
from pyanaconda.modules.storage.disk_initialization.initialization_interface import DiskInitializationInterface
from pyanaconda.modules.storage.disk_selection.selection_interface import DiskSelectionInterface
from pyanaconda.modules.storage.platform import platform, X86, X86EFI
from pyanaconda.modules.storage.storage_interface import StorageInterface
from compare_reference import configure_fedora
from kernel_fixture import filesystem_drivers
from dde_session import guard, storage

configure_fedora()


class LocalTask:
    """Use the real run and result conversion, with one simulated asynchronous poll."""
    def __init__(self, task):
        self.task = task
        self.running = False

    def Start(self):
        self.result = self.task.run()
        self.running = True

    @property
    def IsRunning(self):
        running, self.running = self.running, False
        return running

    def Finish(self):
        assert not self.running

    def GetResult(self):
        return self.task.for_publication().convert_result(self.result)


@contextmanager
def simulation(efi=True, label=None, *, capacity=32 * 1024**3, serial=None):
    """A blank or partitioned sparse disk of the requested byte capacity."""
    with ExitStack() as stack:
        use = stack.enter_context
        use(filesystem_drivers())
        for cls, method in [(InstallerStorage, "do_it"), (InstallerStorage, "reset"), (DeviceTree, "populate")]:
            use(patch.object(cls, method, side_effect=AssertionError("unexpected hardware access")))
        for cls in (official.NVMEModule, official.ISCSIModule, official.FCOEModule, official.ZFCPModule):
            use(patch.object(cls, "reload_module"))
        for info in {type(lvs_info), type(pvs_info)}:
            use(patch.object(info, "cache", property(lambda self: {})))
        use(patch.object(flags, "testing", True))
        use(patch.object(udev, "settle"))
        use(patch.object(arch, "is_efi", return_value=efi))
        ismount = os.path.ismount
        use(patch("os.path.ismount", lambda p: efi if p == "/sys/firmware/efi/efivars" else ismount(p)))
        use(patch("blivet.blivet.capture_output", return_value=""))
        use(patch("pyanaconda.modules.common.task.sleep"))
        use(patch("pyanaconda.modules.storage.partitioning.automatic.automatic_partitioning."
                  "find_existing_installations", return_value=[]))
        target = X86EFI() if efi else X86()
        for name, module in list(sys.modules.items()):
            if name.startswith("pyanaconda.modules.storage") and getattr(module, "platform", None) is platform:
                use(patch.object(module, "platform", target))

        directory = use(TemporaryDirectory())
        image = Path(directory) / "remixdisk"
        with image.open("xb") as f:
            f.truncate(capacity)

        class SparseDisk(DiskDevice):
            _dev_dir = directory

            def read_current_size(self):
                return Size(capacity)

        disk = SparseDisk(image.name, size=Size(capacity), serial=serial)
        assert disk.path == str(image)
        if label:
            disk.format = get_format("disklabel", device=str(image), label_type=label)
            disk.format.exists = True
        bus = {}
        refs = {}

        def publish(obj):
            key = "/fixture/" + str(id(obj))
            if key not in refs:
                refs[key] = obj
                bus[key] = obj.for_publication()
            return key

        def task(obj):
            key = "/task/" + str(len(bus))
            bus[key] = LocalTask(obj)
            return key

        for container in (DeviceTreeContainer, PartitioningContainer):
            use(patch.object(container, "to_object_path", publish))
            use(patch.object(container, "from_object_path", refs.__getitem__))
        use(patch.object(TaskContainer, "to_object_path", task))
        use(patch.object(storage.STORAGE, "get_proxy", lambda key=None: bus[key]))
        use(patch.object(NETWORK, "get_proxy", return_value=Obj(Hostname="sample")))
        use(patch.object(guard, "stamp", return_value={"virtual": "v1"}))
        service = official.StorageService()
        model = service.storage
        model._bootloader = EFIGRUB() if efi else GRUB2()
        model.devicetree._add_device(disk)
        service._set_storage(model)
        tree = service._device_tree_module.for_publication()
        use(patch.object(tree, "FindExistingSystemsWithTask", return_value=task(Obj(run=lambda: None))))
        bus.update({None: StorageInterface(service), storage.DEVICE_TREE: tree,
                    storage.DISK_SELECTION: DiskSelectionInterface(service._disk_selection_module),
                    storage.DISK_INITIALIZATION: DiskInitializationInterface(service._disk_init_module),
                    storage.BOOTLOADER: BootloaderInterface(service._bootloader_module),
                    storage.ISCSI: Obj(IsSupported=lambda: False)})
        yield service, storage.Planner(Obj(space_required=Size("5 GiB")))
        assert image.stat().st_blocks == 0


def layout(scheme="BTRFS", mode="free", root=False, crypt=False):
    return dict(mode=mode, scheme=scheme, disks=["remixdisk"], boot="remixdisk",
                rootBoot=root, encrypt=crypt, passphrase="Test fixture 12345!" if crypt else "")


def reference(service, planner, spec):
    """Separate upstream path. Do not use the Remix request builder or scope checker."""
    disk = "remixdisk"
    model = service.storage.copy()
    model.select_disks([disk])
    erase = spec["mode"] == "erase"
    planner.init.InitializationMode = ac.CLEAR_PARTITIONS_ALL if erase else ac.CLEAR_PARTITIONS_NONE
    planner.init.FormatUnrecognizedEnabled = erase
    planner.init.InitializeLabelsEnabled = True
    planner.init.DrivesToClear = [disk] if erase else []
    planner.boot.Drive = disk
    req = PartitioningRequest()
    req.partitioning_scheme = getattr(ks, "AUTOPART_TYPE_" + spec["scheme"])
    req.encrypted = spec["encrypt"]
    req.passphrase = spec["passphrase"]
    if spec["rootBoot"]:
        req.excluded_mount_points = ["/boot"]
    if spec.get("fs"):
        req.file_system_type = spec["fs"]
    AutomaticPartitioningTask(model, req).run()
    report = StorageValidateTask(model).run()
    if not report.is_valid():
        raise ValueError("\n".join(report.error_messages))
    return model


def signature(model):
    """Ignore random UUIDs and size overrides, retain topology and action order."""
    def role(device):
        return (device.type, device.format.type, device.encrypted, getattr(device.format, "mountpoint", ""))

    return dict(boot=role(model.boot_device), stage1=role(model.bootloader.stage1_device),
                nodes=sorted([(role(d), sorted(p.type for p in d.parents)) for d in model.devices], key=str),
                mounts={path: role(device) for path, device in model.mountpoints.items()},
                actions=[(a.type_string, a.object_string, role(a.device), getattr(a.format, "type", None))
                         for a in model.devicetree.actions.find()])


def verify_review(service, planner, review):
    assert planner.applied() == review
    # Re-read the service-side model at the actual pre-write boundary.
    with patch.object(guard, "verify") as verify:
        guard.consume(service.storage)
        verify.assert_called_once_with(review["actions"], guard.layout(review["mounts"], review["devices"]))


def compare(official_rpm):
    for efi in (True, False):
        for gpt in (True, False):
            with simulation(efi, "gpt" if gpt else None) as (service, planner):
                if not official_rpm:
                    catalog = planner.scan()
                    assert catalog["suggested"] == "remixdisk"
                    assert catalog["efi"] == efi
                    assert set(catalog["rootBootSchemes"]) == {"PLAIN", "BTRFS"}
                    assert not catalog["encryptedBoot"]
                    assert catalog["schemes"][0] == "BTRFS"
                    assert set(catalog["schemes"]) == {"BTRFS", "PLAIN", "LVM", "LVM_THINP"}
                for scheme in ("BTRFS", "PLAIN", "LVM", "LVM_THINP"):
                    for root, crypt in ((False, False), (False, True), (True, False), (True, True)):
                        mode = "erase" if gpt and not root else "free"
                        spec = layout(scheme, mode, root, crypt)
                        if gpt and scheme == "PLAIN":
                            spec["fs"] = "xfs"
                        name = (efi, gpt, scheme, mode, root, crypt)
                        invalid = root and (crypt or scheme.startswith("LVM"))
                        try:
                            if official_rpm:
                                model = reference(service, planner, spec)
                            else:
                                review, kept = planner.plan(catalog, spec, [])
                                assert not kept
                                verify_review(service, planner, review)
                                model = service.storage
                                for path, mib in [("/boot/efi", 600), ("/boot", 2560)]:
                                    if path in model.mountpoints:
                                        assert model.mountpoints[path].size >= Size(f"{mib} MiB")
                                assert len(service.created_partitioning) == 1
                        except ValueError as error:
                            if not invalid or "/boot" not in str(error):
                                raise
                            outcome = {"errors": str(error).splitlines()}
                        else:
                            assert not invalid, name
                            assert ("/boot" not in model.mountpoints) == root
                            assert ("/boot/efi" in model.mountpoints) == efi
                            assert model.mountpoints["/"].encrypted == crypt
                            outcome = signature(model)
                        print("layout", json.dumps([name, outcome], sort_keys=True))


def advanced():
    def row(fs, point, size, kind="PARTITION"):
        return dict(op="new", type=kind, fs=fs, point=point, mib=size)

    for efi in (True, False):
        for gpt in (True, False):
            with simulation(efi, "gpt" if gpt else None) as (service, planner):
                catalog = planner.scan()
                planner.plan(catalog, layout(crypt=True), [])
                automatic = service.applied_partitioning
                assert automatic.request.passphrase
                for kind in ("PARTITION", "LVM", "PARTITION"):
                    spec = layout(mode="advanced")
                    spec["rows"] = [row("efi", "/boot/efi", 600) if efi else row("biosboot", "none", 2),
                                    row("ext4", "/boot", 2560), row("xfs", "/", 15000, kind),
                                    row("swap", "none", 2048)]
                    model, _ = planner.plan(catalog, spec, [])
                    assert not automatic.request.passphrase
                    assert len(service.created_partitioning) == 2
                    assert sum(n["swap"] for n in model["devices"]) == 1
                    verify_review(service, planner, model)
                    assert not planner.init.InitializeLabelsEnabled
                    assert ("/boot/efi" in model["mounts"]) == efi
                    print("advanced", efi, gpt, kind)
                for index, edits in [(0, dict(encrypt=True)), (1, dict(type="LVM")),
                                     (2, dict(type="LVM_THINP", encrypt=True)), (3, dict(type="LVM_THINP"))]:
                    bad = spec["rows"].copy()
                    bad[index] = dict(bad[index], **edits)
                    try:
                        planner.plan(catalog, dict(spec, rows=bad), [])
                    except ValueError as error:
                        assert "Boot devices" in str(error) or "Thin logical volumes" in str(error)
                    else:
                        raise AssertionError("unexpected factory override")
                    assert not service.applied_partitioning
                planner.plan(catalog, layout(root=True), [])
                assert service.applied_partitioning is automatic
                assert planner.init.InitializeLabelsEnabled


def add_existing(model, parts):
    """Supply already-discovered GPT partitions. Do not commit the parted table."""
    disk = model.disks[0]
    start = 2048
    rows, names = [], {}
    for index, (fs, mib, point) in enumerate(parts, 1):
        end = start + mib * 2048
        disk.format.add_partition(start, end - 1)
        name = disk.name + str(index)
        device = PartitionDevice(name, fmt=get_format(fs, exists=True, uuid="fixture-" + name),
                                 size=Size(f"{mib} MiB"), parents=[disk], exists=True)
        device.parted_partition = disk.format.parted_disk.getPartitionBySector(start)
        model.devicetree._add_device(device)
        start = end
        names[point] = device.name
        rows.append(dict(op="mount", fs=fs, id=device.device_id, point=point, format=point in ("/", "/boot")))

    def discover(tree):
        entries = {point: tree.get_device_by_name(name) for point, name in names.items()}
        if "/" not in entries or None in entries.values():
            return []
        return [Root(name="Existing", devices=list(entries.values()), mounts=entries)]

    model.roots = discover(model.devicetree)
    return discover, names, rows


def existing():
    for boot, data in ((False, False), (True, False), (False, True)):
        with simulation(label="gpt") as (service, planner):
            parts = [("efi", 600, "/boot/efi"), ("ext4", 14000, "/"), ("xfs", 3000, "/home")]
            if boot:
                parts.append(("ext4", 2600, "/boot"))
            if data:
                parts = [("ext4", 2048, "/data")]
            discover, names, rows = add_existing(service.storage, parts)
            with patch("pyanaconda.modules.storage.partitioning.automatic.automatic_partitioning."
                       "find_existing_installations", side_effect=discover):
                catalog = planner.scan()
                modes = ("free", "reclaim", "erase") if data else ("manual", "reinstall", "advanced", "erase")
                for mode in modes:
                    spec = layout("PLAIN", mode)
                    if mode == "reinstall":
                        spec["system"] = names["/"]
                        spec["scheme"] = catalog["systems"][0]["scheme"]
                        assert spec["scheme"] == "PLAIN"
                    elif mode in ("manual", "advanced"):
                        spec["rows"] = rows
                    elif mode == "reclaim":
                        spec["rows"] = [dict(op="delete", id=names["/data"])]
                    review, keep = planner.plan(catalog, spec, [])
                    verify_review(service, planner, review)
                    destroyed = {a[2] for a in review["actions"] if a[0] == "destroy"}
                    if mode in ("erase", "reclaim"):
                        assert not keep and set(names.values()) <= destroyed
                    elif mode == "free":
                        assert names["/data"] in keep and not destroyed
                    else:
                        assert names["/home"] in keep and names["/boot/efi"] in keep
                        assert review["mounts"] == names
                        assert destroyed == {names[p] for p in ("/", "/boot") if p in names}
                    print("existing", boot, data, mode)


def reclaim():
    with simulation(label="gpt") as (service, planner):
        add_existing(service.storage, [("ext4", 20000, "/data")])
        device = service.storage.partitions[0]
        # Supply the results a filesystem size probe would normally return.
        device.format._resizable = True
        device.format._size = device.size
        device.format._min_instance_size = Size("2 GiB")
        catalog = planner.scan()
        for mib in (1024, 8192):
            spec = layout("PLAIN", "reclaim")
            spec["rows"] = [dict(op="shrink", id=device.name, mib=mib)]
            try:
                model, keep = planner.plan(catalog, spec, [])
            except ValueError as error:
                assert mib == 1024 and "Invalid size" in str(error)
                assert not service.applied_partitioning
                continue
            assert mib == 8192 and device.name not in keep
            resized = next(n for n in model["devices"] if n["id"] == device.name)
            assert int(resized["bytes"]) == 8192 * 1024**2
            assert (int(resized["end"]) - int(resized["start"]) + 1) * 512 == int(resized["bytes"])
            assert [a[:2] for a in model["actions"][:2]] == [["resize", "format"], ["resize", "device"]]
            verify_review(service, planner, model)
            print("shrink", mib)


def multiple_disks():
    with simulation() as (service, planner):
        first = service.storage.disks[0]
        image = Path(first.path).with_name("second")
        with image.open("xb") as f:
            f.truncate(int(first.size))
        second = type(first)("second", size=first.size)
        service.storage.devicetree._add_device(second)
        service._set_storage(service.storage)
        catalog = planner.scan()
        assert len(catalog["usable"]) == 2 and not catalog["suggested"]
        for scheme in ("PLAIN", "BTRFS", "LVM"):
            for disks in (["second"], ["second", "remixdisk"]):
                for mode in ("free", "erase"):
                    spec = dict(layout(scheme, mode), disks=disks, boot="second")
                    model, _ = planner.plan(catalog, spec, [])
                    assert set(model["selected"]) == set(disks)
                    assert set(model["clear"]) == (set(disks) if mode == "erase" else set())
                    assert [n["id"] for n in model["devices"] if n["stage1"]] == [model["mounts"]["/boot/efi"]]
                    assert model["mounts"]["/boot/efi"] == "second1"
                    assert all(set(a[4]["disks"].split(",")) <= set(disks) for a in model["actions"])
                    verify_review(service, planner, model)
                    print("multi", scheme, len(disks), mode)
        assert image.stat().st_blocks == 0


if __name__ == "__main__":
    compare(sys.argv[1] == "official")
    if sys.argv[1] == "remix":
        advanced()
        existing()
        reclaim()
        multiple_disks()
