"""Compare the reviewed effects with the user's grants. No partitioning policy here."""
from pathlib import PurePosixPath

from .capacity import BOOT_MIB, DISK_MIB, ESP_MIB, MIB, ROOT_MIB

METHODS = dict(erase="AUTOMATIC", free="AUTOMATIC", reclaim="AUTOMATIC",
               reinstall="AUTOMATIC", manual="MANUAL", advanced="INTERACTIVE")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def flag(data, key):
    value = data.get(key, False)
    require(isinstance(value, bool), f"Invalid flag {key}")
    return value


def size(row):
    value = row.get("mib")
    require(type(value) is int and 0 < value < 2**44, "Enter a positive size in MiB.")
    return value * MIB


def in_scope(node, disks):
    return not node["protected"] and bool(node["disks"]) and set(node["disks"]) <= disks


class Scope:
    def __init__(self, catalog, request):
        self.before = {n["id"]: n for n in catalog["devices"]}
        self.disks = set(request["disks"])
        self.drive = request["boot"]
        self.mode = request["mode"]
        self.method = METHODS[self.mode]
        self.root_boot = flag(request, "rootBoot")
        self.root_fs = request.get("fs") if self.method == "AUTOMATIC" else None
        require(self.disks and self.disks <= set(catalog["usable"]) and self.drive in self.disks,
                "Select the installation disks and a boot disk from that selection.")
        for key in self.disks:
            require(in_scope(self.before[key], self.disks), f"Protected or incomplete disk {key}")
        require(sum(int(self.before[d]["bytes"]) for d in self.disks) >= DISK_MIB * MIB,
                f"Select at least {DISK_MIB} MiB of storage.")
        self.clear = self.disks if self.mode == "erase" else set()
        self.delete = set()
        self.resize = set()
        self.format = set()
        self.keep = {}
        self.mounts = {}
        self.rows = request.get("rows", [])
        if self.mode == "reinstall":
            self._system(catalog, request)
        if self.mode in ("reclaim", "manual", "advanced"):
            require(self.rows, "No changes specified.")
            self._edits(catalog)
        else:
            require(not self.rows, "Remove changes from the previous layout first.")

    def existing(self, key):
        node = self.before[key]
        require(in_scope(node, self.disks), f"Cannot modify {key} on the selected disks.")
        return node

    def _system(self, catalog, request):
        systems = [s for s in catalog["systems"] if "/" in s["mounts"]]
        require(len(systems) == 1 and systems[0]["mounts"]["/"] == request["system"],
                "Select the intended root and home in manual mode for multiple installations.")
        points = systems[0]["mounts"]
        require("/home" in points, "No separate home to keep. Assign mount points explicitly.")
        for point in ("/", "/boot", "/home", "/boot/efi"):
            if point not in points:
                continue
            key = points[point]
            self.existing(key)
            if point in ("/", "/boot"):
                self.format.add(key)
                if point == "/boot":
                    self.delete.add(key)
            else:
                self.keep[point] = key

    def _edits(self, catalog):
        used = set()
        allowed = {"manual": {"mount"}, "advanced": {"mount", "new", "delete"},
                   "reclaim": {"shrink", "delete"}}[self.mode]
        for row in self.rows:
            operation = row["op"]
            require(operation in allowed, "Unexpected operation for this partitioning method.")
            key = row.get("id")
            if operation != "new":
                node = self.existing(key)
                require(key not in used, f"Duplicate request for {key}")
                used.add(key)
                if operation == "delete":
                    require(not node["disk"], "Use whole-disk mode to clear a disk.")
                    self.delete.add(key)
                    continue
                if operation == "shrink":
                    require(size(row) < int(node["bytes"]), f"{key} would not shrink.")
                    self.resize.add(key)
                    continue
            else:
                require(not key, "New volumes cannot replace an existing device.")
                size(row)
            fmt = row["fs"]
            point = row["point"]
            options = row.get("options", "")
            require(not any(c.isspace() or ord(c) < 32 for c in options), "Invalid mount options.")
            reformat = operation == "new" or flag(row, "format")
            if not reformat:
                require(fmt == node["fs"], f"Reusing {key} requires its current file system.")
            else:
                require(fmt in catalog["formats"], f"Unsupported format {fmt}")
            if fmt in ("swap", "biosboot", "prepboot"):
                require(point == "none", f"Invalid mount point for {fmt}")
                require(fmt == "swap" or operation == "new", "Keep existing firmware areas intact.")
            else:
                require(point.startswith("/") and not point.startswith("//")
                        and str(PurePosixPath(point)) == point and ".." not in point.split("/")
                        and not any(c.isspace() or ord(c) < 32 for c in point),
                        "Assign an absolute mount point before formatting.")
                require(point not in self.mounts, f"Duplicate mount point {point}")
                self.mounts[point] = row
            if operation == "mount":
                if reformat:
                    self.format.add(key)
                else:
                    self.keep[point if point != "none" else f"swap:{key}"] = key
        if self.mode != "reclaim":
            require("/" in self.mounts, "Select the root file system /.")

    def _initialized_disks(self, model, nodes):
        """Recognize only Blivet's complete empty-disk initialization sequence.

        Even with CLEAR_PARTITIONS_NONE, initializing a disk can produce a
        destroy-format action for the empty placeholder or an empty disklabel.
        Never authorize that action alone, or infer emptiness from the new tree.
        """
        formats = {}
        for kind, obj, key, _, attrs in model["actions"]:
            if key in self.disks and obj == "format":
                formats.setdefault(key, []).append((kind, attrs.get("format")))
        initialized = set()
        for key, changes in formats.items():
            before = self.before[key]
            after = nodes.get(key)
            if (not before["disk"] or before["fs"] not in ("", "disklabel")
                    or "children" not in before or not set(before["children"]) <= self.delete
                    or not after or not after["disk"] or after["fs"] != "disklabel"):
                continue
            create = ("create", "disklabel")
            if changes == [("destroy", before["fs"]), create] or (not before["fs"] and changes == [create]):
                initialized.add(key)
        return initialized

    def check(self, model):
        nodes = {n["id"]: n for n in model["devices"]}
        points = model["mounts"]
        require("/" in points and model["bootDevice"], "No validated root or boot device.")
        if self.root_boot:
            require("/boot" not in points, "Anaconda proposed a separate /boot. Review the layout.")
        if self.root_fs:
            require(nodes[points["/"]]["fs"] == self.root_fs, "Unexpected root file system.")
        for node in nodes.values():
            if node.get("stage1") or node.get("swap"):
                require(in_scope(node, self.disks), f"Boot or swap outside selection: {node['id']}")
            if node.get("stage1"):
                require(self.drive in node["disks"], "The actual bootloader target is on another disk.")
        if model.get("efi"):
            esp = nodes.get(points.get("/boot/efi"))
            require(esp and esp["fs"] == "efi" and self.drive in esp["disks"],
                    "EFI system partition does not match the selected boot disk.")
        for point, key in points.items():
            require(in_scope(nodes[key], self.disks), f"Mount outside selection {point} ({key})")
        require(in_scope(nodes[model["bootDevice"]], self.disks), "Unexpected boot device.")
        for point, minimum in (("/", ROOT_MIB), ("/boot", BOOT_MIB), ("/boot/efi", ESP_MIB)):
            if point in points and (point != "/boot" or points[point] != points["/"]):
                require(int(nodes[points[point]]["bytes"]) >= minimum * MIB,
                        f"{point} requires at least {minimum} MiB.")
        for point, key in self.keep.items():
            require(key in nodes and (nodes[key].get("swap") if point.startswith("swap:")
                                      else points.get(point) == key)
                    and nodes[key]["uuid"] == self.before[key]["uuid"],
                    f"Missing preserved device {key} for {point}")
        for point, row in self.mounts.items():
            require(point in points and nodes[points[point]]["fs"] == row["fs"],
                    f"Requested file system missing at {point}")
            if row["op"] == "mount" and not self.before[row["id"]]["type"].startswith("btrfs"):
                require(points[point] == row["id"], f"Anaconda changed the destination of {point}.")
            if flag(row, "encrypt"):
                require(nodes[points[point]]["encrypted"], f"Missing encryption for {point}")
        initialized = self._initialized_disks(model, nodes)
        changed, removed, resized = set(), set(), set()
        for kind, obj, key, name, attrs in model["actions"]:
            disks = set(filter(None, attrs.get("disks", "").split(",")))
            require(disks and disks <= self.disks, f"Unexpected action on {name}")
            require(attrs.get("existing") in ("True", "False"), f"Unknown device state for {name}")
            if attrs["existing"] == "False" and kind == "create":
                continue
            node = self.before.get(key)
            require(node and in_scope(node, self.disks), f"Unidentified change to {name}")
            require(key not in self.keep.values(), f"Would modify preserved device {name}")
            changed.add(key)
            if kind == "destroy" and obj == "device":
                removed.add(key)
            if kind == "resize" and obj == "device":
                resized.add(key)
            if disks <= self.clear or key in self.delete:
                continue
            if (key in self.format and (obj == "format" or node["type"].startswith("btrfs"))):
                continue
            if kind == "resize" and key in self.resize:
                continue
            if key in initialized and obj == "format" and disks == {key}:
                continue
            raise ValueError(f"Unexpected {kind} {obj} on {name}")
        require(self.delete - self.format <= removed and self.resize <= resized,
                "Requested removal or resize is missing from the applied plan.")
        for key in self.resize:
            after = nodes.get(key)
            require(after and 0 < int(after["bytes"]) < int(self.before[key]["bytes"])
                    and after["uuid"] == self.before[key]["uuid"],
                    f"Anaconda did not shrink the selected device {key}.")
        for key in self.format:
            require(key in changed, f"Reformatting is missing from the plan for {key}.")
        return [key for key, n in self.before.items() if key in nodes and key not in changed
                and in_scope(n, self.disks)]
