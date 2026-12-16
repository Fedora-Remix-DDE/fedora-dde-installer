from copy import deepcopy
import unittest

from dde_session.capacity import MIB
from dde_session.scope import Scope


def device(name, fs, size, disk="sda", protected=False):
    return dict(id=name, uuid="uuid-" + name, disks=[disk], fs=fs,
                bytes=str(size * MIB), protected=protected, encrypted=False, existing=True,
                type="partition" if name != disk else "disk", disk=name == disk)


def mount(key, fs, point, reformat=False):
    return dict(op="mount", id=key, fs=fs, point=point, format=reformat)


def action(key, kind="destroy", obj="format", disk="sda"):
    return [kind, obj, key, key, {"existing": "True", "disks": disk}]


class ScopeTest(unittest.TestCase):
    def setUp(self):
        self.devices = [device("sda", "disklabel", 32768), device("sdb", "disklabel", 65536, "sdb"),
                        device("sda1", "efi", 600), device("sda2", "xfs", 2560),
                        device("sda3", "btrfs", 16384), device("sda10", "ext4", 8192),
                        device("sda11", "ntfs", 1024), device("live", "iso9660", 8192, "live", True)]
        self.catalog = dict(usable=["sda", "sdb"], devices=self.devices, formats=["efi", "xfs", "ext4", "btrfs"])
        self.data = dict(disks=["sda"], boot="sda", mode="manual",
                         rows=[mount("sda3", "btrfs", "/"), mount("sda1", "efi", "/boot/efi"),
                               mount("sda10", "ext4", "/home")])
        self.model = dict(devices=deepcopy(self.devices), bootDevice="sda3", actions=[],
                          mounts={"/": "sda3", "/boot/efi": "sda1", "/home": "sda10"})

    def check(self):
        return Scope(self.catalog, self.data).check(self.model)

    def test_root_boot_has_no_implicit_ext4_requirement(self):
        for fs in ("ext4", "xfs", "btrfs"):
            self.devices[4]["fs"] = self.model["devices"][4]["fs"] = self.data["rows"][0]["fs"] = fs
            self.assertIn("sda10", self.check())
            self.assertNotIn("/boot", self.model["mounts"])

    def test_minimums_in_bytes_new_and_existing(self):
        self.data["rows"].append(mount("sda2", "xfs", "/boot"))
        self.model["mounts"]["/boot"] = self.model["bootDevice"] = "sda2"
        for index, minimum in [(2, 600), (3, 2560), (4, 12288)]:
            item = self.model["devices"][index]
            for existing in (True, False):
                item["existing"] = existing
                for sector in (512, 4096):
                    with self.subTest(role=item["fs"], existing=existing, sector=sector):
                        item["bytes"] = str(minimum * MIB - sector)
                        with self.assertRaisesRegex(ValueError, "MiB"):
                            self.check()
                        item["bytes"] = str(minimum * MIB)
                        self.check()
                        item["bytes"] = str(minimum * MIB + sector)
                        self.check()

    def test_bios_no_esp(self):
        del self.model["mounts"]["/boot/efi"]
        del self.data["rows"][1]
        self.devices[2]["fs"] = self.model["devices"][2]["fs"] = "biosboot"
        self.assertIn("sda1", self.check())

    def test_no_unrequested_format_or_deletion(self):
        for key in ("sda1", "sda2", "sda10", "sda", "sda11"):
            self.model["actions"] = [action(key)]
            with self.assertRaises(ValueError):
                self.check()

    def test_explicit_reclaim_only(self):
        self.data.update(mode="reclaim", rows=[dict(op="delete", id="sda11")])
        self.model["actions"] = [action("sda11")]
        with self.assertRaises(ValueError):
            self.check()
        self.model["actions"] = [action("sda11", obj="device")]
        self.check()
        self.model["actions"].append(action("sda1"))
        with self.assertRaises(ValueError):
            self.check()

    def test_duplicate_mount_empty_mount_stale_row(self):
        for row in (mount("sda2", "xfs", "/", True), mount("sda2", "xfs", "", True),
                    mount("sda10", "ext4", "/var"), mount("sda2", "xfs", "/var/../../boot")):
            self.data["rows"].append(row)
            with self.assertRaises(ValueError):
                self.check()
            self.data["rows"].pop()

    def test_protected_and_overlapping_dependencies(self):
        self.data.update(mode="erase", rows=[])
        for key in ("sdb", "live"):
            self.model["actions"] = [action(key, disk=key)]
            with self.assertRaises(ValueError):
                self.check()
        self.model["actions"] = [action("sda1", disk="sda,sdb")]
        with self.assertRaises(ValueError):
            self.check()
        self.data["disks"].append("live")
        with self.assertRaises(ValueError):
            self.check()

    def test_missing_or_replaced_home(self):
        self.model["devices"][5]["uuid"] = "recreated"
        with self.assertRaises(ValueError):
            self.check()
        self.model["mounts"].pop("/home")
        with self.assertRaises(ValueError):
            self.check()

    def test_ambiguous_reinstall(self):
        self.data.update(mode="reinstall", system="sda3", rows=[])
        sys = dict(mounts=self.model["mounts"])
        self.catalog["systems"] = [sys, sys]
        with self.assertRaises(ValueError):
            self.check()
        self.catalog["systems"].pop()
        self.model["actions"] = [action("sda3")]
        self.assertIn("sda10", self.check())
        self.model["actions"] += [action("sda10")]
        with self.assertRaises(ValueError):
            self.check()

    def test_explicit_shrink_missing(self):
        self.data.update(mode="reclaim", rows=[dict(id="sda11", op="shrink", mib=512)])
        with self.assertRaises(ValueError):
            self.check()
        self.model["actions"] = [action("sda11", "resize", "device")]
        with self.assertRaises(ValueError):
            self.check()
        self.model["devices"][6]["bytes"] = str(512 * MIB)
        self.check()
        self.model["devices"][6]["uuid"] = "different"
        with self.assertRaises(ValueError):
            self.check()

    def test_initialization_requires_complete_sequence_and_empty_disk(self):
        self.data.update(mode="free", rows=[], disks=["sda", "sdb"])
        disk = self.devices[1]
        disk["children"] = []
        destroy = action("sdb", disk="sdb")
        create = action("sdb", "create", disk="sdb")
        create[-1]["format"] = "disklabel"
        for fs in ("", "disklabel"):
            destroy[-1]["format"] = disk["fs"] = fs
            self.model["actions"] = [destroy, create]
            self.check()
            for wrong in ([destroy], [create, destroy], [destroy, create, create]):
                self.model["actions"] = wrong
                with self.assertRaises(ValueError):
                    self.check()
        self.model["actions"] = [destroy, create]
        for child in (["unknown"], ["sdb1"]):
            disk["children"] = child
            with self.assertRaises(ValueError):
                self.check()
        disk["children"] = []
        disk["fs"] = destroy[-1]["format"] = "xfs"
        with self.assertRaises(ValueError):
            self.check()
        disk["fs"] = destroy[-1]["format"] = ""
        create[-1]["disks"] = "sda,sdb"
        with self.assertRaises(ValueError):
            self.check()

    def test_free_space_must_not_erase(self):
        self.data.update(mode="free", rows=[])
        self.model["actions"] = [action("sda11")]
        with self.assertRaises(ValueError):
            self.check()
        self.data.update(mode="erase")
        self.check()

    def test_smaller_16_gb_needs_a_feasible_boot_layout(self):
        disk_bytes = 16_000_000_000
        esp = 600 * MIB
        self.devices[0]["bytes"] = str(disk_bytes)
        self.model["devices"][4]["bytes"] = str(disk_bytes - esp - 2 * MIB)
        self.check()
        self.model["mounts"]["/boot"] = "sda2"
        self.model["devices"][4]["bytes"] = str(disk_bytes - esp - 2560 * MIB - 2 * MIB)
        with self.assertRaisesRegex(ValueError, "12288"):
            self.check()

    def test_foreign_efi_or_swap_and_missing_format(self):
        self.model["devices"][1]["swap"] = True
        with self.assertRaisesRegex(ValueError, "outside"):
            self.check()
        self.model["devices"][1]["swap"] = False
        self.model["efi"] = True
        self.model["devices"][2]["fs"] = "vfat"
        with self.assertRaisesRegex(ValueError, "EFI"):
            self.check()
        self.model["devices"][2]["fs"] = "efi"
        self.data["rows"][0]["format"] = True
        with self.assertRaisesRegex(ValueError, "Reformatting"):
            self.check()

    def test_explicit_root_boot_cannot_be_silently_changed(self):
        self.data.update(mode="free", rows=[], rootBoot=True)
        self.model["mounts"]["/boot"] = "sda2"
        with self.assertRaisesRegex(ValueError, "separate"):
            self.check()
