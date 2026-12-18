"""In-memory integration with the actual RPM classes. Never populate a host device tree."""
import json
from contextlib import contextmanager, ExitStack
from pathlib import Path
from types import SimpleNamespace as Obj
import unittest
from unittest.mock import Mock, PropertyMock, patch
from tempfile import TemporaryDirectory

from blivet.deviceaction import ActionCreateDevice, ActionCreateFormat
from blivet.devices import StorageDevice
from blivet.formats import get_format
from blivet.size import Size
from pyanaconda.modules.storage.bootloader.efi import EFIGRUB
from pyanaconda.modules.storage.bootloader.grub2 import GRUB2
from pyanaconda.modules.storage.devicetree.viewer import DeviceTreeViewer
from pyanaconda.modules.storage.installation import CreateStorageLayoutTask
from pyanaconda.modules.storage.partitioning.automatic.automatic_partitioning import AutomaticPartitioningTask
from pyanaconda.modules.storage.partitioning.manual.manual_partitioning import ManualPartitioningTask
from pyanaconda.modules.storage.platform import EFI
from pyanaconda.modules.common.structures.partitioning import MountPointRequest, PartitioningRequest
from pyanaconda.modules.common.structures.storage import DeviceActionData
from pyanaconda.modules.common.structures.validation import ValidationReport
from dde_session import guard, storage, engine, product
from dde_session.transaction import Session
from kernel_fixture import filesystem_drivers


class Disk(StorageDevice):
    _type = "disk"
    _is_disk = True


class Partition(StorageDevice):
    parted_partition = None
    _type = "partition"


def partition(fs="ext4", point="/", label="gpt", encrypted=False, size="18 GiB"):
    disk = Disk("fixture-drive")
    disk.format.label_type = label
    p = Partition("fixture-part", size=Size(size), parents=[disk], fmt=get_format(fs, mountpoint=point))
    p._encrypted = encrypted
    return p


@contextmanager
def manual_fixture():
    """Real Fedora manual partitioning API with a memory-only disk and fake bus."""
    from dasbus.typing import get_variant
    from pyanaconda.modules.common.structures.storage import DeviceData, DeviceFormatData
    from pyanaconda.modules.storage.devicetree.model import InstallerStorage
    from pyanaconda.modules.storage.partitioning.manual.manual_module import ManualPartitioningModule

    events = []
    root = partition("xfs", None)
    disk = root.disks[0]
    devices = {d.name: d for d in [disk, root]}
    model = Obj(devices=list(devices.values()), bootloader=Obj(stage1_device=disk),
                devicetree=Obj(actions=Obj(find=lambda: []),
                               get_device_by_device_id=lambda k, **kw: devices[k]), mountpoints={})
    class Viewer(DeviceTreeViewer):
        storage = model

    viewer = Viewer()
    api = Obj(GetDevices=lambda: list(devices), GetDisks=lambda: [disk.name], GetAncestors=lambda ids: [],
              GetMountPoints=viewer.get_mount_points, GetActions=viewer.get_actions,
              GetBootDevice=lambda: InstallerStorage.boot_device.fget(model).device_id,
              GetDeviceData=lambda k: DeviceData.to_structure(viewer.get_device_data(k)),
              GetFormatData=lambda k: DeviceFormatData.to_structure(viewer.get_format_data(k)),
              GetFreeSpaceForSystem=lambda points: 16 * 1024**3)
    part = ManualPartitioningModule().for_publication()
    report = ValidationReport.to_structure(ValidationReport())
    select = Obj(ValidateSelectedDisks=lambda disks: report)
    init = Obj()
    boot = Obj(IsEFI=lambda: False)
    class Partitioning:
        GetDeviceTree = staticmethod(lambda: "/tree")
        ConfigureWithTask = staticmethod(lambda: "/configure")
        ValidateWithTask = staticmethod(lambda: "/validate")
        Requests = property(lambda self: part.Requests, lambda self, value: setattr(part, "Requests", value))

    def configure():
        reqs = MountPointRequest.from_structure_list(part.Requests)
        ManualPartitioningTask(model, reqs)._configure_partitioning(model)
        model.mountpoints[root.format.mountpoint] = root
        events.append("configure")

    def validate():
        if not GRUB2().is_valid_stage2_device(root):
            raise AssertionError("Invalid simulated stage2 device")
        events.append("validate")

    def apply(path):
        if path != "/manual":
            raise AssertionError("Unexpected partitioning method")
        service.AppliedPartitioning = path
        events.append("apply")

    def task(callback):
        return Obj(Start=callback, IsRunning=False, Finish=lambda: events.append("finish"),
                   GetResult=lambda: get_variant("a{sv}", report))

    service = Obj(ResetPartitioning=lambda: events.append("reset"),
                  CreatePartitioning=lambda m: "/" + m.lower(), ApplyPartitioning=apply)
    proxies = {None: service, storage.DEVICE_TREE: api, storage.DISK_SELECTION: select,
               storage.DISK_INITIALIZATION: init, storage.BOOTLOADER: boot, storage.ISCSI: Obj(),
               "/manual": Partitioning(), "/tree": api, "/configure": task(configure),
               "/validate": task(validate)}
    with patch.object(storage.STORAGE, "get_proxy", side_effect=lambda key=None: proxies[key]), \
            patch.object(guard, "stamp", return_value={"virtual": "v1"}):
        planner = storage.Planner(Obj(space_required=Size("5 GiB")))
        planner.identities = {"virtual": "v1"}
        catalog = dict(devices=[storage.device(api, k) for k in devices], formats=["xfs"],
                       usable=[disk.name])
        catalog["devices"][0]["bytes"] = str(32 * 1024**3)
        yield planner, catalog, disk, root, events


@contextmanager
def settings_fixture():
    """Exercise the production settings adapter against only in-process proxies."""
    from dde_session import settings
    from pyanaconda.modules.common.structures.policy import PasswordPolicy
    config = settings.Settings.__new__(settings.Settings)
    config.users = Obj(ClearRootPassword=Mock(), CheckAdminUserExists=lambda: True,
                       RootPassword="", IsRootPasswordCrypted=False, IsRootAccountLocked=True,
                       Users=[], SetCryptedRootPassword=Mock())
    config.net = Obj(GetActivatedInterfaces=lambda: ["fixture-nic"], Hostname="live")
    config.tz = Obj(Timezone="Asia/Shanghai", IsUTC=False, NTPEnabled=False, TimeSources=[])
    config.default_sources = config.default_switch = []
    config.options = dict(zones=["Asia/Shanghai"], layouts=["us", "de"], locales=["zh_CN.UTF-8"])
    config.loc = Obj(PopulateMissingKeyboardConfigurationWithTask=lambda: "/populate",
                     Language="zh_CN.UTF-8", XLayouts=["us"], LayoutSwitchOptions=[],
                     VirtualConsoleKeymap="us")
    task = Obj(Start=lambda: setattr(config.loc, "VirtualConsoleKeymap", "us"),
               IsRunning=False, Finish=Mock())
    with patch.object(settings.LOCALIZATION, "get_proxy", return_value=task), \
            patch.object(settings, "get_policy", PasswordPolicy.from_defaults):
        yield config


@contextmanager
def settings_services(locales):
    from pyanaconda.modules.localization.localization import LocalizationInterface, LocalizationService
    from pyanaconda.modules.network.network_interface import NetworkInterface
    from pyanaconda.modules.timezone.timezone import TimezoneInterface, TimezoneService
    from pyanaconda.modules.users.users import UsersInterface, UsersService
    from pyanaconda.input_checking import RUNTIME
    from dde_session import settings

    # Instantiate only in-memory services. NetworkManager, localed and
    # the Live runtime are outside this process.
    with ExitStack() as stack:
        use = stack.enter_context
        users = UsersInterface(UsersService())
        tz = TimezoneInterface(TimezoneService())
        loc = LocalizationInterface(LocalizationService())
        network = Mock(hostname="live", get_activated_interfaces=lambda: ["sim0"])
        network.set_hostname = lambda host: setattr(network, "hostname", host)
        use(patch.object(settings.NETWORK, "get_proxy", return_value=NetworkInterface(network)))
        use(patch.object(settings.TIMEZONE, "get_proxy", return_value=tz))
        use(patch.object(settings.USERS, "get_proxy", return_value=users))
        use(patch.object(RUNTIME, "get_proxy", return_value=Obj(PasswordPolicies={})))
        task = Obj(Start=lambda: setattr(loc, "VirtualConsoleKeymap", "us"), IsRunning=False, Finish=Mock())
        use(patch.object(loc, "PopulateMissingKeyboardConfigurationWithTask", return_value="/keyboard"))
        use(patch.object(settings.LOCALIZATION, "get_proxy", lambda path=None: task if path else loc))
        use(patch.object(settings, "installed_locales", return_value=locales))
        yield settings.Settings()


class Official(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.enterClassContext(filesystem_drivers())

    def test_task_polling_and_finish(self):
        task = Mock()
        type(task).IsRunning = PropertyMock(side_effect=[True, True, False, False])
        with patch.object(storage.STORAGE, "get_proxy", return_value=task), \
                patch("pyanaconda.modules.common.task.sleep") as wait:
            self.assertIs(storage.run_task("/task"), task)
            task.Start.assert_called_once_with()
            task.Finish.assert_called_once_with()
            self.assertEqual(wait.call_count, 2)
            task.Finish.side_effect = RuntimeError("configure failed")
            with self.assertRaisesRegex(RuntimeError, "configure failed"):
                storage.run_task("/task")

    def test_task_timeout_does_not_read_results(self):
        task = Mock(IsRunning=True)
        with patch.object(storage.STORAGE, "get_proxy", return_value=task), \
                patch("dde_session.tasks.monotonic", side_effect=[0, 301]):
            with self.assertRaises(TimeoutError):
                storage.run_task("/task")
            task.Finish.assert_not_called()
            task.GetResult.assert_not_called()

    def test_keyboard_timeout_stops_before_partitioning(self):
        from dde_session import settings, transport
        task = Mock(IsRunning=True)
        adapter = engine.Engine.__new__(engine.Engine)
        adapter.planner = Mock()
        adapter.planner.plan.return_value = ({}, [])
        adapter.source = lambda: {}
        adapter.scan = lambda rescan: dict(source={})
        session = Session(adapter)
        scan = session.connect()["scan"]
        data = dict(users=[dict(name="fixture", password="Fixture.932!Long", admin=True)],
                    language="zh_CN.UTF-8", timezone="Asia/Shanghai", layouts=["us"], rtc="auto",
                    hostname="desktop")
        with settings_fixture() as adapter.settings, \
                patch.object(settings.LOCALIZATION, "get_proxy", return_value=task), \
                patch("dde_session.tasks.monotonic", side_effect=[0, 301]):
            result = transport.dispatch(session, session.request, dict(op="preview", scan=scan,
                                                                       layout={}, settings=data))
        self.assertEqual(result["state"], "failed")
        self.assertIsNone(result["token"])
        adapter.planner.plan.assert_called_once()
        task.Finish.assert_not_called()
        with self.assertRaises(ValueError):
            session.request(dict(op="rescan"))

    def test_desktop_interface(self):
        from types import SimpleNamespace
        from pyanaconda import display

        interface = display.DesktopInterface(None, None)
        self.assertEqual(interface.tty_num, 1)
        with patch.object(display, "_record_error") as record:
            interface.showError("bad")
            record.assert_called_once_with("bad")
            interface.showDetailedError("bad", "details")
            record.assert_called_with("bad", "details")

        with patch.object(display, "thread_manager") as threads, \
                patch("pyanaconda.payload.manager.payloadMgr") as payload:
            payload.report.is_valid.return_value = True
            interface.setup(None)
            waited = [c.args[0] for c in threads.wait.call_args_list]
            self.assertEqual(waited, ["AnaStorageThread", "AnaPayloadRestartThread", "AnaPayloadThread"])
            self.assertNotIn("AnaWaitForConnectingNMThread", waited)

        options = SimpleNamespace(liveinst=True, noninteractive=False, display_mode="graphical")
        anaconda = SimpleNamespace(display_mode=None, interactive_mode=True, log_display_mode=Mock(),
                                   payload=object())
        target = SimpleNamespace(is_image=False, is_directory=False)
        with patch.dict("os.environ", {"DDE_SESSION_UID": "1000"}, clear=False), \
                patch.object(display, "conf", SimpleNamespace(target=target)), \
                patch.object(display.startup_utils, "check_memory"):
            display.setup_display(anaconda, options)
            self.assertEqual(anaconda.interactive_mode, True)
            self.assertIsInstance(anaconda._intf, display.DesktopInterface)
            options.noninteractive = True
            with patch.object(display, "_record_error") as record:
                with self.assertRaisesRegex(RuntimeError, "interactive"):
                    display.setup_display(anaconda, options)
                record.assert_called_once_with("Expected an interactive Anaconda Live session")

    def test_account_commands_run_inside_target(self):
        from pyanaconda.core import users as account
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "etc").mkdir()
            (root / "etc/passwd").write_text("")
            (root / "etc/group").write_text("")
            calls = []

            def redirect(command, args, **kwargs):
                calls.append((command, list(args), kwargs.get("root")))
                return 0

            proc = Mock(returncode=0)
            proc.communicate = Mock(return_value=(b"", b""))
            with patch.object(account.util, "execWithRedirect", side_effect=redirect), \
                    patch.object(account.util, "startProgram", return_value=proc) as start, \
                    patch.object(account.util, "restorecon"):
                account.create_group("fixturegroup", root=tmp)
                account.create_user("fixtureuser", password="$6$fixture", is_crypted=True, root=tmp)
            self.assertIn(("groupadd", ["fixturegroup"], tmp), calls)
            self.assertTrue(any(command == "useradd" and root == tmp and "-R" not in args
                                for command, args, root in calls))
            self.assertTrue(any(command == "chage" and args == ["-d", "", "fixtureuser"] and root == tmp
                                for command, args, root in calls))
            self.assertTrue(all(root == tmp and "-R" not in args for _, args, root in calls))
            start.assert_called_once()
            self.assertEqual(start.call_args.args[0], ["chpasswd", "-e"])
            self.assertEqual(start.call_args.kwargs["root"], tmp)

    def test_preview_storage_failure_leaves_settings_untouched(self):
        adapter = engine.Engine.__new__(engine.Engine)
        adapter.source = lambda: {"source": "x"}
        adapter.planner = Mock()
        adapter.planner.boot.DetectWindows.return_value = False
        adapter.planner.plan.side_effect = ValueError("storage plan failed")
        adapter.settings = Mock()
        adapter.settings.prepare.return_value = {"plan": 1}
        data = dict(layout=dict(mode="free", encrypt=False, rows=[]),
                    settings={"users": []})
        with self.assertRaisesRegex(ValueError, "storage plan failed"):
            adapter.preview({"source": {"source": "x"}}, data)
        adapter.settings.prepare.assert_called_once()
        adapter.settings.apply.assert_not_called()

    def test_settings_apply_rolls_back_on_failure(self):
        from dde_session import settings
        with settings_services(["zh_CN.UTF-8", "en_US.UTF-8"]) as config:
            config.choices()
            first = dict(users=[dict(name="alice", admin=True, password="Fixture.xe0921!Quick")],
                         root="Fixture.xe0921!Quick", language="zh_CN.UTF-8", timezone="Asia/Shanghai",
                         layouts=["us"], rtc="utc", servers=["time.example.org"], ntp=True, hostname="first")
            original = config.configure(first, False, [])
            fingerprint = config.fingerprint()
            second = dict(first, users=[dict(name="bob", admin=True, password="Fixture.xe0921!Other")],
                          root="", language="en_US.UTF-8", layouts=["us", "de"], ntp=False,
                          servers=[], hostname="second")
            with patch.object(settings, "run_preparation_task", side_effect=RuntimeError("keyboard failed")):
                with self.assertRaisesRegex(RuntimeError, "keyboard failed"):
                    config.configure(second, True, [])
            self.assertEqual(config.current(), original)
            self.assertEqual(config.fingerprint(), fingerprint)

    def test_graphical_default_target_verification(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "usr/lib/systemd/system").mkdir(parents=True)
            (root / "etc/systemd/system").mkdir(parents=True)
            (root / "usr/lib/systemd/system/graphical.target").write_text("[Unit]\n")
            link = root / "etc/systemd/system/default.target"
            link.symlink_to("/usr/lib/systemd/system/graphical.target")
            product.verify_graphical_default_target(tmp)
            link.unlink()
            link.symlink_to("/usr/lib/systemd/system/multi-user.target")
            with self.assertRaisesRegex(RuntimeError, "multi-user"):
                product.verify_graphical_default_target(tmp)
            link.unlink()
            link.write_text("not a symlink\n")
            with self.assertRaisesRegex(RuntimeError, "symlink"):
                product.verify_graphical_default_target(tmp)
            link.unlink()
            (root / "usr/lib/systemd/system/graphical.target").unlink()
            link.symlink_to("../../../usr/lib/systemd/system/graphical.target")
            with self.assertRaisesRegex(RuntimeError, "missing"):
                product.verify_graphical_default_target(tmp)

    def test_real_blivet_stage2(self):
        for cls, label in [(EFIGRUB, "gpt"), (GRUB2, "gpt"), (GRUB2, "msdos")]:
            for fs in ("ext4", "xfs", "btrfs"):
                loader = cls()
                for encrypted in (True, False):
                    root = partition(fs, "/", label, encrypted)
                    valid = loader.is_valid_stage2_device(root)
                    with self.subTest(firmware=cls.__name__, label=label, fs=fs, encrypted=encrypted):
                        self.assertEqual(valid, not encrypted or loader.encryption_support, loader.errors)
                        self.assertTrue(loader.is_valid_stage2_device(partition("xfs", "/boot", label)))
                    print("stage2", cls.__name__, label, fs, "encrypted", encrypted, "allowed", valid)

    def test_automatic_template_and_exclusion(self):
        caps = {s.mountpoint: int(s.size.get_bytes()) for s in EFI().partitions}
        self.assertEqual(caps["/boot"], 2560 * 1024**2)
        self.assertEqual(caps["/boot/efi"], 600 * 1024**2)
        part = Obj()
        data = dict(scheme="BTRFS", rootBoot=True)
        storage.automatic(part, None, Obj(rows=[], mode="free"), data)
        req = PartitioningRequest.from_structure(part.Request)
        model = Obj(get_fstype=lambda point: "ext4", get_disk_free_space=lambda: Size("64 GiB"))
        specs = AutomaticPartitioningTask._get_partitioning(model, req.partitioning_scheme, req)
        self.assertIn("/", [s.mountpoint for s in specs])
        self.assertNotIn("/boot", [s.mountpoint for s in specs])
        self.assertEqual(req.excluded_mount_points, ["/boot"])

    def test_manual_request_keeps_home_and_no_boot(self):
        part = Obj()
        storage.manual(part, [dict(id="a", fs="xfs", point="/"), dict(id="b", fs="ext4", point="/home")])
        requests = MountPointRequest.from_structure_list(part.Requests)
        devices = {"a": partition("xfs", None), "b": partition("ext4", None)}
        model = Obj(devicetree=Obj(get_device_by_device_id=devices.get))
        ManualPartitioningTask(model, requests)._configure_partitioning(model)
        self.assertEqual([d.format.mountpoint for d in devices.values()], ["/", "/home"])

    def test_reinstall_preserves_boot_location(self):
        for separate in (True, False):
            points = {"/": partition("btrfs"), "/home": partition("btrfs", "/home")}
            if separate:
                points["/boot"] = partition("xfs", "/boot")
            part = Obj()
            storage.automatic(part, None, Obj(rows=[], mode="reinstall", keep={"/home": "b"}),
                              dict(scheme="BTRFS"))
            req = PartitioningRequest.from_structure(part.Request)
            model = Obj(roots=[Obj(mounts=points)], bootloader=EFIGRUB())
            result = AutomaticPartitioningTask._adjust_boot_in_reuse_request(model, req)
            self.assertEqual("/boot" in result.reformatted_mount_points, separate)
            self.assertEqual("/boot" in result.excluded_mount_points, not separate)
            self.assertEqual(req.removed_mount_points, ["/boot"])

    def test_efi_candidate_floor(self):
        loader = EFIGRUB()
        part = partition("efi", "/boot/efi", size="599 MiB")
        self.assertFalse(loader.is_valid_stage1_device(part, early=True))
        self.assertIn("600", str(loader.errors))

    def test_preview_through_official_storage_write_boundary(self):
        p = partition()
        commands = [ActionCreateDevice(p), ActionCreateFormat(p, fmt=p.format)]
        events = []
        tree = Obj(actions=Obj(find=lambda: commands), teardown_all=lambda: events.append("teardown"),
                   get_device_by_device_id=lambda key, **kwargs: p)
        model = Obj(devicetree=tree, devices=[p], bootloader=Obj(stage1_device=p), dump_state=Mock(), turn_on_swap=Mock(), mountpoints={"/": p}, do_it=lambda cb: events.append("do_it"))

        class Viewer(DeviceTreeViewer):
            storage = model

        bus_tree = Obj(GetActions=lambda: DeviceActionData.to_structure_list(Viewer().get_actions()))
        actions = storage.actions(bus_tree)
        self.assertEqual([a[1] for a in actions], ["device", "format"])
        task = CreateStorageLayoutTask(model)
        task._setup_bootable_devices = lambda s: events.append("bootable")
        with TemporaryDirectory() as tmp:
            receipt = Path(tmp) / "approval"
            devices = {"fixture-drive": "original"}
            verify = guard.verify
            hook = lambda a, m: verify(a, m, receipt, lambda _: devices)
            with patch.object(guard, "verify", side_effect=hook):
                guard.authorize(actions, {"/": "wrong-device"}, devices, receipt)
                with self.assertRaises(RuntimeError):
                    task._turn_on_filesystems(model)
                self.assertEqual(events, [])
                node = guard.node_data(Viewer().get_device_data(p.device_id), Viewer().get_format_data(p.device_id))
                guard.authorize(actions, guard.layout(Viewer().get_mount_points(), [node]), devices, receipt)
                task._turn_on_filesystems(model)
                with self.assertRaises(FileNotFoundError):
                    task._turn_on_filesystems(model)
        self.assertEqual(events, ["teardown", "do_it", "bootable"])
        print(json.dumps({"actions": actions, "boundary": events}))

    def test_boss_task_once(self):
        adapter = engine.Engine.__new__(engine.Engine)
        adapter.boss = Obj(InstallWithTasks=Mock(return_value=["/task1"]), InstallationStatus="not_started",
                           PendingErrorMessage="", ActiveInstallationTask="/task1")
        calls = []

        class Signal:
            def connect(self, callback):
                self.emit = callback
                calls.append("subscribe")

        task = Obj(IsRunning=False, ProgressChanged=Signal(), Failed=Signal(), Stopped=Signal(),
                   ErrorRaised=Signal(), Start=lambda: calls.append("Start"), Steps=10,
                   Finish=lambda: calls.append("Finish"))
        session = Session(adapter)
        session.state = "running"
        with patch.object(engine.DBus, "get_proxy", return_value=task):
            adapter.start(session)
        self.assertEqual(calls, ["subscribe"] * 4 + ["Start"])
        task.ProgressChanged.emit(3, "Copy")
        self.assertEqual(session.step, 3)
        adapter.boss.InstallationStatus = "failed"
        task.Stopped.emit()
        self.assertEqual(calls[-1], "Finish")
        self.assertEqual(session.state, "failed")

    def test_missing_stopped_and_failed_final_status_read(self):
        for completed, reachable in [(False, False), (False, True), (True, True)]:
            adapter = engine.Engine.__new__(engine.Engine)
            adapter.task = Mock(IsRunning=False)
            adapter.boss = Mock(InstallationStatus="succeeded", PendingErrorMessage="fixture")
            if not completed:
                adapter.task.Finish.side_effect = RuntimeError("failed task")
            if not reachable:
                type(adapter.boss).PendingErrorMessage = PropertyMock(side_effect=OSError("bus unavailable"))
            session = Session(adapter)
            session.state, session.task_path = "running", "/running"
            with patch.object(guard, "RECEIPT") as receipt:
                receipt.exists.return_value = False
                session.refresh()
                adapter.finish(session)  # Late duplicate Stopped.
            self.assertEqual(session.state, "succeeded" if completed else "failed")
            self.assertEqual(bool(session.problem), not completed)
            adapter.task.Finish.assert_called_once_with()

    def test_response_reply_lost(self):
        adapter = engine.Engine.__new__(engine.Engine)
        adapter.task = Mock(IsRunning=True, Progress=(1, "running"), Steps=5)
        adapter.boss = Obj(ActiveInstallationTask="/same", PendingErrorType="yesno",
                           PendingErrorMessage="First?")
        session = Session(adapter)
        session.state, session.task_path = "running", "/same"
        session.refresh()
        original = session.pending["token"]
        session.refresh()
        self.assertEqual(session.pending["token"], original)
        adapter.task.RespondToError.side_effect = OSError("reply lost")
        with self.assertRaises(ValueError):
            session.request({"op": "respond", "token": original, "continue": True})
        self.assertNotEqual(session.pending["token"], original)
        adapter.task.RespondToError.assert_called_once_with(True)
        adapter.task.RespondToError.side_effect = None
        session.request({"op": "respond", "token": session.pending["token"], "continue": False})
        session.refresh()
        self.assertIsNone(session.pending)
        adapter.boss.PendingErrorType = "fatal"
        adapter.boss.PendingErrorMessage = "Installation aborted"
        session.refresh()
        self.assertEqual(session.problem, "Installation aborted")

    def test_no_target_cleanup_outside_target_and_failure_propagates(self):
        with patch("pyanaconda.core.util.execWithRedirect", return_value=1) as rpm:
            with self.assertRaises(RuntimeError):
                product.remove_live_packages("/")
            rpm.assert_not_called()
            with TemporaryDirectory() as tmp:
                path = Path(tmp) / "usr/bin/rpm"
                path.parent.mkdir(parents=True)
                path.touch()
                with self.assertRaises(RuntimeError):
                    product.remove_live_packages(tmp)
                rpm.assert_called_once_with("rpm", ["--erase", "fedora-dde-installer"], root=tmp)

    def test_real_dbus_structures_from_request_to_commit_barrier(self):
        """Replace hardware and the bus transport, keep the production request and readback."""
        with manual_fixture() as (planner, catalog, disk, root, events):
            data = dict(disks=[disk.name], boot=disk.name, mode="manual",
                        rows=[dict(op="mount", id=root.name, fs="xfs", point="/")])
            result, keep = planner.plan(catalog, data, [])
            self.assertEqual(result["mounts"], {"/": root.name})
            self.assertEqual(result["bootDevice"], root.name)
            self.assertEqual(result["clear"], [])
            self.assertIn(root.name, keep)
            self.assertEqual(planner.applied(), result)
            self.assertEqual(events, ["reset", "configure", "finish", "validate", "finish", "apply"])
            print("planner", events, result["mounts"])

    def test_live_copy_records_efi_filters_and_reports_failure(self):
        from pyanaconda.modules.payloads.payload.live_image import installation as image
        from pyanaconda.modules.common.errors.installation import PayloadInstallationError
        with TemporaryDirectory() as tmp:
            source = Path(tmp) / "source"
            target = Path(tmp) / "target"
            for directory in (source, target):
                (directory / "boot/efi/EFI/BOOT").mkdir(parents=True)
            task = image.InstallFromImageTask(str(target), str(source))
            with patch.object(image.os, "sync"), patch.object(image, "execReadlines", return_value=[]) as base, \
                    patch.object(image, "execWithRedirect", return_value=23) as efi:
                with self.assertRaises(PayloadInstallationError):
                    task.run()
                self.assertIn("/boot/loader/", base.call_args.args[1])
                self.assertIn("/EFI/BOOT/", efi.call_args.args[1])
                self.assertIn("/loader/", efi.call_args.args[1])
                self.assertEqual(efi.call_args.args[1][-2], str(source / "boot/efi") + "/")

    def test_foreign_boot_entry_and_kernel_failure(self):
        from pyanaconda.modules.storage.bootloader import utils
        with TemporaryDirectory() as tmp:
            entry = Path(tmp) / "boot/loader/entries/other.conf"
            entry.parent.mkdir(parents=True)
            entry.write_text("title Other\ninitrd one\ninitrd two\n")
            kernel = Path(tmp) / "lib/modules/fixture/vmlinuz"
            kernel.parent.mkdir(parents=True)
            kernel.touch()
            with patch.object(utils, "execWithRedirect", return_value=1) as call:
                with self.assertRaises(utils.BootloaderInstallationError):
                    utils.create_bls_entries(tmp, None, ["fixture"])
                self.assertEqual(call.call_args.args[0], "kernel-install")
                self.assertEqual(entry.read_text(), "title Other\ninitrd one\ninitrd two\n")

    def test_transport_survives_glib_callback_error(self):
        import os
        import threading
        import time
        from dde_session import transport
        from dde_session.transaction import Session

        class Context:
            def __init__(self):
                self.calls = 0

            def pending(self):
                return self.calls == 0

            def iteration(self, blocking):
                self.calls += 1
                raise RuntimeError("fixture D-Bus callback failed")

        context = Context()
        session = Session(Mock())
        results = []
        with TemporaryDirectory() as tmp:
            directory = Path(tmp)
            with patch.object(transport, "GLib", Obj(
                    MainContext=Obj(default=lambda: context))):
                thread = threading.Thread(target=lambda: results.append(
                    transport.serve(session, os.getuid(), directory)), daemon=True)
                thread.start()
                time.sleep(.15)
                session.closed = True
                thread.join(2)
            self.assertFalse(thread.is_alive())
            self.assertEqual(results, [2])
            self.assertTrue((directory / "session-ready").is_file())
            self.assertFalse((directory / "session.sock").exists())

    def test_local_socket_disconnect_and_reconnect(self):
        import os
        import socket
        import threading
        import time

        from dde_session.transport import serve

        class Backend:
            planner = Mock()

            def scan(self, rescan):
                return {"mock": True}

            def preview(self, catalog, data):
                return {"plan": "mock"}

            def fingerprint(self, review):
                return guard.digest(review)

            def arm(self, review, fingerprint):
                self.armed = True

            def start(self, session):
                session.task_path = "/same-task"
                session.progress(5, 10, "Copy")

            def recover(self, session):
                session.finish(True)

        with TemporaryDirectory() as tmp:
            directory = Path(tmp)
            path = directory / "session.sock"
            result = []
            server = threading.Thread(target=lambda: result.append(serve(Session(Backend()), os.getuid(), directory)),
                                      daemon=True)
            server.start()
            for i in range(200):
                if path.is_socket():
                    break
                time.sleep(.01)
            def connect():
                s = socket.socket(socket.AF_UNIX)
                s.settimeout(4)
                s.connect(str(path))
                return s

            def exchange(channel, request):
                channel.write(json.dumps(request).encode() + b"\n")
                return json.loads(channel.readline())

            with connect() as client, client.makefile("rwb", buffering=0) as stream:
                initial = json.loads(stream.readline())
                preview = exchange(stream, dict(op="preview", scan=initial["scan"]))
                commit = dict(op="commit", scan=initial["scan"], token=preview["token"], approved=True)
                self.assertEqual(exchange(stream, commit)["task"], "/same-task")
            with connect() as client, client.makefile("rwb", buffering=0) as stream:
                final = json.loads(stream.readline())
                self.assertEqual(final["state"], "succeeded")
                self.assertEqual(final["task"], "/same-task")
                self.assertIn("error", exchange(stream, commit))
                exchange(stream, dict(op="close"))
            server.join(2)
            self.assertEqual(result, [0])
            self.assertFalse(path.exists())

    def test_account_clock_and_l10n_are_real_module_data(self):
        from pyanaconda.modules.common.structures.user import UserData
        data = dict(users=[dict(name="testuser", admin=True, password="Fixture.xe0921!Quick")],
                    timezone="Asia/Shanghai", rtc="auto", language="zh_CN.UTF-8",
                    ntp=True, servers=["clock.example.net"], layouts=["us", "de"], hostname="desktop")
        with settings_fixture() as config:
            result = config.configure(data, False, [])
            user, = UserData.from_structure_list(config.users.Users)
            self.assertTrue(user.is_crypted and "wheel" in user.groups)
            self.assertNotIn(data["users"][0]["password"], json.dumps(result))
            self.assertTrue(result["rootLocked"])
            self.assertFalse(result["utc"])
            self.assertEqual(result["servers"], ["clock.example.net"])
            self.assertEqual(result["layouts"], ["us", "de"])
            self.assertEqual(result["console"], "us")
            data["users"][0]["name"] = "root"
            with self.assertRaises(ValueError):
                config.configure(data, True, [])

    def test_official_settings_interfaces_and_account_changes(self):
        with settings_services(["zh_CN.UTF-8"]) as config:
            choices = config.choices()
            self.assertIn("Asia/Shanghai", choices["zones"])
            self.assertTrue({"us", "de"} <= set(choices["layouts"]))
            for admin, root in [(True, False), (False, False), (False, True), (True, False)]:
                data = dict(users=[dict(name="testuser", password="Fixture.xe0921!Quick", admin=admin)],
                            root="Fixture.xe0921!Quick" if root else "", language="zh_CN.UTF-8",
                            timezone="Asia/Shanghai", layouts=["us", "de"], rtc="auto",
                            servers=["time.example.org"], ntp=True, hostname="desktop")
                if not admin and not root:
                    with self.assertRaisesRegex(ValueError, "administrator"):
                        config.configure(data, True, [])
                    continue
                result = config.configure(data, True, [])
                self.assertEqual(result["rootLocked"], not root)
                self.assertEqual(result["users"][0]["admin"], admin)
                for field in ("hostname", "timezone", "language", "layouts", "servers", "ntp"):
                    self.assertEqual(result[field], data[field])
                self.assertTrue(result["utc"])
                self.assertEqual(config.fingerprint(), config.fingerprint())

    def test_payload_requires_an_active_readable_image(self):
        adapter = engine.Engine.__new__(engine.Engine)
        adapter.planner = Obj(payload=Obj(space_required=Size("4 GiB")))
        payload = Obj(Type="LIVE_OS", Sources=[])
        with TemporaryDirectory() as tmp:
            source = Obj(Type="LIVE_OS_IMAGE", ImagePath=str(Path(tmp) / "fixture"))
            proxies = {None: Obj(ActivePayload="/live"), "/live": payload, "/image": source}
            with patch.object(engine.PAYLOADS, "get_proxy", side_effect=lambda key=None: proxies[key]), \
                    patch.object(guard, "identity", return_value="fixture-source"):
                with self.assertRaises(ValueError):
                    adapter.source()
                payload.Sources = ["/image"]
                with self.assertRaises(ValueError):
                    adapter.source()
                Path(source.ImagePath).touch()
                self.assertEqual(adapter.source()["required"], str(4 * 1024**3))
                adapter.planner.payload.space_required = Size(0)
                with self.assertRaises(ValueError):
                    adapter.source()

    def test_validation_warnings_and_errors(self):
        report = ValidationReport()
        report.warning_messages.append("warn")
        warnings = []
        storage.validate(ValidationReport.to_structure(report), warnings)
        self.assertEqual(warnings, ["warn"])
        report.error_messages.append("stop")
        with self.assertRaisesRegex(ValueError, "stop"):
            storage.validate(ValidationReport.to_structure(report), warnings)


if __name__ == "__main__":
    unittest.main(verbosity=2)
