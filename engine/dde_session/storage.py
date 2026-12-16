"""Fedora 45 Storage service adapter. All size arguments on the bus are bytes."""
from ipaddress import ip_address

from dasbus.typing import unwrap_variant
from blivet import devicefactory
from pykickstart import constants as ks
from pyanaconda.core import constants as ac
from pyanaconda.core.configuration.anaconda import conf
from pyanaconda.core.storage import (
    DEVICE_TYPES, PARTITION_ONLY_FORMAT_TYPES, SUPPORTED_DEVICE_TYPES, get_supported_autopart_choices,
)
from pyanaconda.modules.common.constants.objects import (
    BOOTLOADER, DEVICE_TREE, DISK_INITIALIZATION, DISK_SELECTION, ISCSI,
)
from pyanaconda.modules.common.constants.services import STORAGE
from pyanaconda.modules.common.structures.device_factory import DeviceFactoryRequest as Factory
from pyanaconda.modules.common.structures.iscsi import Credentials, Node, Portal
from pyanaconda.modules.common.structures.partitioning import MountPointRequest, PartitioningRequest
from pyanaconda.modules.common.structures.storage import (
    DeviceActionData, DeviceData, DeviceFormatData, OSData,
)
from pyanaconda.modules.common.structures.validation import ValidationReport
from pyanaconda.modules.storage.bootloader.factory import BootLoaderFactory
from pyanaconda.ui.lib.space import FileSystemSpaceChecker
from pyanaconda.ui.lib.storage import apply_disk_selection, reset_bootloader, reset_storage

from . import capacity, guard
from .scope import Scope, flag, require, size
from .tasks import run_preparation_task

TYPES = (*SUPPORTED_DEVICE_TYPES, DEVICE_TYPES.MD, DEVICE_TYPES.BTRFS)
SCHEMES = {"BTRFS": ks.AUTOPART_TYPE_BTRFS, "PLAIN": ks.AUTOPART_TYPE_PLAIN,
           "LVM": ks.AUTOPART_TYPE_LVM, "LVM_THINP": ks.AUTOPART_TYPE_LVM_THINP,
           "STRATIS": ks.AUTOPART_TYPE_STRATIS}


# AutomaticPartitioningTask._check_reused_scheme checks the device type
# of /home, independent of the file system on it.
BY_DEVICE_TYPE = {"partition": "PLAIN", "btrfs subvolume": "BTRFS", "lvmlv": "LVM",
                  "lvmthinlv": "LVM_THINP", "stratis filesystem": "STRATIS"}


def supported_schemes():
    """Advertise Anaconda's available choices in profile preference order."""
    available = {value for _, value in get_supported_autopart_choices()}
    schemes = [name for name, value in SCHEMES.items() if value in available]
    return sorted(schemes, key=lambda name: SCHEMES[name] != conf.storage.default_scheme)


def run_task(path):
    return run_preparation_task(STORAGE.get_proxy(path))


def validate(data, warnings):
    report = ValidationReport.from_structure(data)
    require(report.is_valid(), "\n".join(report.error_messages))
    warnings.extend(report.warning_messages)


def device(tree, key):
    d = DeviceData.from_structure(tree.GetDeviceData(key))
    f = DeviceFormatData.from_structure(tree.GetFormatData(key))
    return guard.node_data(d, f)


def actions(tree):
    return [guard.action_fields(a) for a in DeviceActionData.from_structure_list(tree.GetActions())]


def automatic(part, tree, scope, data):
    request = PartitioningRequest()
    request.partitioning_scheme = SCHEMES[data["scheme"]]
    if data.get("fs"):
        require(data["scheme"] in ("PLAIN", "LVM", "LVM_THINP")
                and data["fs"] in ("ext2", "ext3", "ext4", "xfs"), "Unsupported automatic format.")
        request.file_system_type = data["fs"]
    request.hibernation = flag(data, "hibernate")
    request.encrypted = flag(data, "encrypt")
    if request.encrypted:
        request.passphrase = data["passphrase"]
    if flag(data, "rootBoot"):
        request.excluded_mount_points = ["/boot"]
    if scope.mode == "reinstall":
        require(not request.encrypted, "Unlock existing storage before reinstallation.")
        request.reused_mount_points = list(scope.keep)
        request.reformatted_mount_points = ["/"]
        request.removed_mount_points = ["/boot"]
    part.Request = PartitioningRequest.to_structure(request)
    for row in scope.rows:
        key = row["id"]
        if row["op"] == "delete":
            tree.RemoveDevice(key)
        else:
            require(tree.IsDeviceShrinkable(key), f"{key} cannot be shrunk.")
            low, high = tree.GetDeviceSizeLimits(key)
            require(low <= size(row) <= high, f"Invalid size for {key} ({low}–{high} bytes).")
            tree.ShrinkDevice(key, size(row))


def manual(part, rows):
    requests = []
    for row in rows:
        request = MountPointRequest()
        request.device_spec = row["id"]
        request.mount_point = row["point"]
        request.reformat = flag(row, "format")
        request.format_type = row["fs"]
        request.mount_options = row.get("options", "")
        requests.append(request)
    part.Requests = MountPointRequest.to_structure_list(requests)


def interactive(tree, scope, names, password, warnings):
    for row in scope.rows:
        if row["op"] == "delete":
            tree.DestroyDevice(row["id"])
            continue
        if row["op"] == "new":
            req = Factory()
            req.device_type = DEVICE_TYPES[row["type"]]
            require(req.device_type in TYPES, "Unsupported device type.")
            req.disks = names
            req.mount_point = row["fs"] if row["point"] == "none" else row["point"]
            # Like Anaconda's AddDialog, skip path validation for swap and
            # firmware partitions. Scope has checked the "none" sentinel.
            if row["point"] != "none":
                validate(tree.ValidateMountPoint(req.mount_point), warnings)
            req.format_type = row["fs"]
            req.device_size = size(row)
            req.device_encrypted = flag(row, "encrypt")
            # The upstream factory silently overrides these requests. Never
            # return a review for a different device type or encryption mode.
            if req.mount_point.startswith("/boot") or req.format_type in PARTITION_ONLY_FORMAT_TYPES:
                require(req.device_type == DEVICE_TYPES.PARTITION and not req.device_encrypted,
                        "Boot devices require an unencrypted partition.")
            if req.device_type == DEVICE_TYPES.LVM_THINP:
                require(req.format_type != "swap" and not req.device_encrypted,
                        "Thin logical volumes do not support swap or per-volume encryption.")
            raid = row.get("raid", "")
            if raid:
                require(raid in tree.GetSupportedRaidLevels(req.device_type), "Unsupported RAID level.")
                validate(tree.ValidateRaidLevel(raid, len(names)), warnings)
                if req.device_type == DEVICE_TYPES.MD:
                    req.device_raid_level = raid
                else:
                    req.container_raid_level = raid
            tree.AddDevice(Factory.to_structure(req))
        else:
            key = row["id"]
            require(tree.IsDeviceEditable(key), f"Cannot edit {key}.")
            original = tree.GenerateDeviceFactoryRequest(key)
            req = Factory.from_structure(original)
            req.mount_point = "" if row["point"] == "none" else row["point"]
            req.reformat = flag(row, "format")
            req.format_type = row["fs"]
            edited = Factory.to_structure(req)
            validate(tree.ValidateDeviceFactoryRequest(edited), warnings)
            tree.ChangeDevice(edited, original)
    for key in tree.FindUnconfiguredLUKS():
        require(password, f"Missing passphrase for {key}.")
        tree.SetDevicePassphrase(key, password)


class Planner:
    def __init__(self, payload):
        self.payload = payload
        self.storage = STORAGE.get_proxy()
        self.tree = STORAGE.get_proxy(DEVICE_TREE)
        self.selection = STORAGE.get_proxy(DISK_SELECTION)
        self.init = STORAGE.get_proxy(DISK_INITIALIZATION)
        self.boot = STORAGE.get_proxy(BOOTLOADER)
        self.iscsi = STORAGE.get_proxy(ISCSI)
        self.path = None
        self._partitioning_paths = {}

    def reset(self):
        self.storage.ResetPartitioning()
        if self.path and self.path == self._partitioning_paths.get("AUTOMATIC"):
            STORAGE.get_proxy(self.path).SetPassphrase("")
        reset_bootloader()
        self.selection.SelectedDisks = []
        self.init.InitializationMode = ac.CLEAR_PARTITIONS_NONE
        self.init.DrivesToClear = []
        self.init.DevicesToClear = []
        self.init.FormatUnrecognizedEnabled = False
        self.path = None

    def scan(self, rescan=False):
        # The Storage service selects the only available disk at startup.
        # Never carry that selection across an explicit disk refresh.
        initial = self.selection.SelectedDisks if not rescan else []
        self.reset()
        if rescan:
            reset_storage(scan_all=True, retry=False)
        tree = self.tree
        run_task(tree.FindExistingSystemsWithTask())
        nodes = [device(tree, key) for key in tree.GetDevices()]
        protected = set(self.selection.ProtectedDevices)
        usable = set(self.selection.GetUsableDisks())
        for n in nodes:
            if protected.intersection((n["name"], n["path"], n["id"])) or n["protected"]:
                n["protected"] = True
                usable.difference_update(n["disks"])
            if n["disk"] and n["id"] in usable:
                n["free"] = str(tree.GetDiskFreeSpace([n["id"]]))
                n["reclaimable"] = str(tree.GetDiskReclaimableSpace([n["id"]]))
        systems = OSData.from_structure_list(tree.GetExistingSystems())
        self.identities = guard.stamp(n["path"] for n in nodes if n["existing"]
                                      and (n["disk"] or n["type"] == "partition")
                                      and usable.intersection(n["disks"]))
        fs = set(tree.GetSupportedFileSystems()) | {"swap"}
        fs.add("efi" if self.boot.IsEFI() else "biosboot")
        visible = {n["id"] for n in nodes if n["disk"] and not n["protected"]}
        usable.intersection_update(visible)
        suggested = initial[0] if len(initial) == 1 and usable == set(initial) else ""
        schemes = supported_schemes()
        loader = BootLoaderFactory.get_class()
        home_schemes = {n["id"]: BY_DEVICE_TYPE.get(n["type"], "") for n in nodes}
        return dict(devices=nodes, suggested=suggested, usable=sorted(usable), formats=sorted(fs),
                    systems=[dict(name=s.os_name, mounts=s.mount_points,
                                  scheme=home_schemes.get(s.mount_points.get("/home"), "")) for s in systems],
                    schemes=schemes, encryptedBoot=loader.encryption_support,
                    rootBootSchemes=[s for t, s in BY_DEVICE_TYPE.items()
                                     if t in loader.stage2_device_types and s in schemes],
                    types=[x.name for x in TYPES if devicefactory.is_supported_device_type(x)],
                    efi=self.boot.IsEFI(), capacity=capacity.policy(), iscsi=self.iscsi.IsSupported())

    def unlock(self, key, password, catalog):
        require(any(n["id"] == key and n["fs"] == "luks" and not n["protected"]
                    and set(n["disks"]) <= set(catalog["usable"]) for n in catalog["devices"]),
                "Invalid encrypted device.")
        require(self.tree.UnlockDevice(key, password), "Cannot unlock this device.")

    def attach(self, data):
        portal = Portal()
        portal.ip_address = str(ip_address(data["address"]))
        portal.port = "3260"
        credentials = Credentials()
        credentials.username = data.get("user", "")
        credentials.password = data.get("password", "")
        args = (Portal.to_structure(portal), Credentials.to_structure(credentials))
        if self.iscsi.CanSetInitiator() and data.get("initiator"):
            self.iscsi.Initiator = data["initiator"]
        task = run_task(self.iscsi.DiscoverWithTask(*args, ac.ISCSI_INTERFACE_DEFAULT))
        nodes = Node.from_structure_list(unwrap_variant(task.GetResult()))
        matches = [n for n in nodes if n.name == data["target"]]
        require(len(matches) == 1, "Select one discovered target\n" + "\n".join(n.name for n in nodes))
        run_task(self.iscsi.LoginWithTask(*args, Node.to_structure(matches[0])))

    def plan(self, catalog, data, warnings):
        self.reset()
        scope = Scope(catalog, data)
        self.check_identity()
        ids = sorted(scope.disks)
        names = [scope.before[key]["name"] for key in ids]
        validate(self.selection.ValidateSelectedDisks(ids), warnings)
        apply_disk_selection(names, reset_boot_drive=True)
        self.init.InitializationMode = ac.CLEAR_PARTITIONS_ALL if scope.clear else ac.CLEAR_PARTITIONS_NONE
        self.init.FormatUnrecognizedEnabled = bool(scope.clear)
        self.init.InitializeLabelsEnabled = scope.method == "AUTOMATIC"
        self.init.DrivesToClear = names if scope.clear else []
        self.boot.Drive = scope.before[scope.drive]["name"]
        self.boot.KeepBootOrder = flag(data, "keepOrder")
        # ResetPartitioning drops the playground. Creating a new module
        # on every preview would retain every old request in the service.
        if scope.method not in self._partitioning_paths:
            self._partitioning_paths[scope.method] = self.storage.CreatePartitioning(scope.method)
        self.path = self._partitioning_paths[scope.method]
        part = STORAGE.get_proxy(self.path)
        tree = STORAGE.get_proxy(part.GetDeviceTree())
        if scope.method == "AUTOMATIC":
            automatic(part, tree, scope, data)
        elif scope.method == "MANUAL":
            manual(part, scope.rows)
        else:
            interactive(tree, scope, ids, data.get("passphrase"), warnings)
        run_task(part.ConfigureWithTask())
        task = run_task(part.ValidateWithTask())
        validate(unwrap_variant(task.GetResult()), warnings)
        draft = actions(tree), tree.GetMountPoints()
        self.storage.ApplyPartitioning(self.path)
        model = self.applied()
        require(draft == (model["actions"], model["mounts"]), "Applied layout differs from draft.")
        require(self.boot.Drive == scope.before[scope.drive]["name"], "Boot disk changed.")
        keep = scope.check(model)
        if flag(data, "encrypt"):
            root = model["mounts"]["/"]
            require(any(n["id"] == root and n["encrypted"] for n in model["devices"]),
                    "Root encryption missing.")
        return model, keep

    def check_identity(self):
        require(self.identities and guard.stamp(self.identities) == self.identities,
                "Disk identities have changed. Rescan storage.")

    def applied(self):
        self.check_identity()
        require(self.path and self.storage.AppliedPartitioning == self.path, "Partitioning changed.")
        space = FileSystemSpaceChecker(self.payload)
        require(space.check(), space.error_message)
        tree = self.tree
        return dict(path=self.path, devices=[device(tree, k) for k in sorted(tree.GetDevices())],
                    mounts=tree.GetMountPoints(), actions=actions(tree), bootDevice=tree.GetBootDevice(),
                    boot=self.boot.Drive, efi=self.boot.IsEFI(), keepOrder=self.boot.KeepBootOrder,
                    selected=self.selection.SelectedDisks, clear=self.init.DrivesToClear,
                    available=str(tree.GetFreeSpaceForSystem(["/", "/usr"])))
