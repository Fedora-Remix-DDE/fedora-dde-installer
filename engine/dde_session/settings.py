"""Application of user choices via Anaconda's target configuration modules."""
import logging
import subprocess

from pyanaconda.core.constants import SecretType
from pyanaconda.core.users import check_username, crypt_password
from pyanaconda.input_checking import (
    PasswordCheckRequest, PasswordFIPSCheck, PasswordValidityCheck, get_policy,
)
from pyanaconda.modules.common.constants.services import LOCALIZATION, NETWORK, TIMEZONE, USERS
from pyanaconda.modules.common.structures.keyboard_layout import KeyboardLayout
from pyanaconda.modules.common.structures.timezone import TimeSourceData
from pyanaconda.modules.common.structures.user import UserData
from pyanaconda.network import is_valid_hostname

from .guard import digest
from .scope import flag, require
from .tasks import run_preparation_task

log = logging.getLogger(__name__)


def check_password(name, secret, kind, warnings):
    require(isinstance(secret, str) and secret and "\0" not in secret, "Password required.")
    check = PasswordCheckRequest()
    check.username = name
    check.password = secret
    check.policy = get_policy(kind)
    if kind == "luks":
        check.secret_type = SecretType.PASSPHRASE
        fips = PasswordFIPSCheck()
        fips.run(check)
        require(fips.result.success, fips.result.error_message)
    strength = PasswordValidityCheck()
    strength.run(check)
    result = strength.result
    if not result.success or result.password_quality < check.policy.min_quality:
        message = result.error_message or "Weak password"
        require(not check.policy.is_strict, message)
        warnings.append(f"{kind} · {message}")


def installed_locales():
    values = subprocess.check_output(["/usr/bin/locale", "-a"], text=True).splitlines()
    return sorted({s.replace(".utf8", ".UTF-8") for s in values
                   if ".utf8" in s and "_" in s})


class Settings:
    def __init__(self):
        self.users = USERS.get_proxy()
        self.loc = LOCALIZATION.get_proxy()
        self.net = NETWORK.get_proxy()
        self.tz = TIMEZONE.get_proxy()
        self.default_sources = self.tz.TimeSources
        self.default_host = self.net.Hostname
        self.default_switch = self.loc.LayoutSwitchOptions

    def choices(self):
        zones = self.tz.GetAllValidTimezones()
        layouts = KeyboardLayout.from_structure_list(self.loc.GetKeyboardLayouts())
        self.options = dict(locales=installed_locales(),
                            layouts=sorted({l.layout_id for l in layouts}),
                            timezone=self.tz.Timezone, language=self.loc.Language,
                            zones=sorted(f"{r}/{c}" for r in zones for c in zones[r]),
                            hostname=self.default_host, ntp=self.tz.NTPEnabled,
                            interfaces=self.net.GetActivatedInterfaces())
        return self.options

    def prepare(self, data, auto_utc, warnings):
        """Validate and encode choices without changing any Anaconda module."""
        users = []
        for row in data["users"]:
            name = row["name"]
            require(*check_username(name))
            require(not any(x.name == name for x in users), f"Duplicate user {name}")
            check_password(name, row["password"], "user", warnings)
            user = UserData()
            user.name = name
            user.groups = ["wheel"] if flag(row, "admin") else []
            user.password = crypt_password(row["password"])
            user.is_crypted = True
            user.lock = False
            users.append(user)
        require(users, "A desktop account is required.")
        root = data.get("root", "")
        crypted_root = None
        if root:
            check_password("root", root, "root", warnings)
            crypted_root = crypt_password(root)
        require(any("wheel" in user.groups for user in users) or bool(root),
                "Configure an administrator or unlock root.")

        host = data.get("hostname", "") or self.default_host
        if host:
            require(*is_valid_hostname(host, local=True))
        zone = data["timezone"]
        require(zone in self.options["zones"], "Select an installed time zone.")
        sources = []
        for server in data.get("servers", []):
            require(*is_valid_hostname(server))
            source = TimeSourceData()
            source.hostname = server
            sources.append(source)
        require(data["language"] in self.options["locales"], "Selected locale is missing from Live.")
        layouts = data["layouts"]
        require(layouts and set(layouts) <= set(self.options["layouts"]), "Unknown keyboard layout.")
        return dict(users=UserData.to_structure_list(users), crypted_root=crypted_root,
                    hostname=host, timezone=zone,
                    is_utc={"auto": auto_utc, "utc": True, "local": False}[data["rtc"]],
                    ntp=flag(data, "ntp"),
                    sources=(TimeSourceData.to_structure_list(sources)
                             if sources else list(self.default_sources)),
                    language=data["language"], layouts=list(layouts),
                    switch=(["grp:alt_shift_toggle"] if len(layouts) > 1 else list(self.default_switch)))

    def _snapshot(self):
        return dict(users=self.users.Users,
                    root_password=self.users.RootPassword,
                    root_crypted=self.users.IsRootPasswordCrypted,
                    root_locked=self.users.IsRootAccountLocked,
                    hostname=self.net.Hostname, timezone=self.tz.Timezone,
                    is_utc=self.tz.IsUTC, ntp=self.tz.NTPEnabled,
                    sources=self.tz.TimeSources,
                    language=self.loc.Language, layouts=list(self.loc.XLayouts),
                    switch=list(self.loc.LayoutSwitchOptions),
                    console=self.loc.VirtualConsoleKeymap)

    def _restore(self, snapshot):
        self.users.Users = snapshot["users"]
        if snapshot["root_password"]:
            if not snapshot["root_crypted"]:
                raise RuntimeError("Cannot restore an unencrypted Anaconda root password.")
            self.users.SetCryptedRootPassword(snapshot["root_password"])
        else:
            self.users.ClearRootPassword()
        self.users.IsRootAccountLocked = snapshot["root_locked"]
        self.net.Hostname = snapshot["hostname"]
        self.tz.Timezone = snapshot["timezone"]
        self.tz.IsUTC = snapshot["is_utc"]
        self.tz.NTPEnabled = snapshot["ntp"]
        self.tz.TimeSources = snapshot["sources"]
        self.loc.Language = snapshot["language"]
        self.loc.XLayouts = list(snapshot["layouts"])
        self.loc.LayoutSwitchOptions = list(snapshot["switch"])
        self.loc.VirtualConsoleKeymap = snapshot["console"]

    def apply(self, prepared):
        """Apply a prepared plan atomically; restore the prior module state on failure."""
        snapshot = self._snapshot()
        try:
            if prepared["crypted_root"]:
                self.users.SetCryptedRootPassword(prepared["crypted_root"])
            else:
                self.users.ClearRootPassword()
            self.users.IsRootAccountLocked = not prepared["crypted_root"]
            self.users.Users = prepared["users"]
            self.net.Hostname = prepared["hostname"]
            self.tz.Timezone = prepared["timezone"]
            self.tz.IsUTC = prepared["is_utc"]
            self.tz.NTPEnabled = prepared["ntp"]
            self.tz.TimeSources = prepared["sources"]
            self.loc.Language = prepared["language"]
            self.loc.XLayouts = list(prepared["layouts"])
            self.loc.LayoutSwitchOptions = list(prepared["switch"])
            self.loc.VirtualConsoleKeymap = ""
            run_preparation_task(LOCALIZATION.get_proxy(self.loc.PopulateMissingKeyboardConfigurationWithTask()))
            require(self.loc.VirtualConsoleKeymap, "No corresponding console keyboard map.")
        except BaseException:
            try:
                self._restore(snapshot)
            except Exception:
                log.exception("Failed to restore Anaconda settings after preview failure")
            raise
        return self.current()

    def configure(self, data, auto_utc, warnings):
        return self.apply(self.prepare(data, auto_utc, warnings))

    def current(self):
        users = UserData.from_structure_list(self.users.Users)
        sources = TimeSourceData.from_structure_list(self.tz.TimeSources)
        return dict(users=[dict(name=u.name, admin="wheel" in u.groups, locked=u.lock) for u in users],
                    rootLocked=self.users.IsRootAccountLocked, hostname=self.net.Hostname,
                    interfaces=sorted(self.net.GetActivatedInterfaces()), language=self.loc.Language,
                    layouts=self.loc.XLayouts, console=self.loc.VirtualConsoleKeymap,
                    timezone=self.tz.Timezone, utc=self.tz.IsUTC, ntp=self.tz.NTPEnabled,
                    servers=[s.hostname for s in sources])

    def fingerprint(self):
        users = UserData.from_structure_list(self.users.Users)
        return digest([self.current(), [u.password for u in users], self.users.RootPassword])
