"""Application of user choices via Anaconda's target configuration modules."""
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

    def configure(self, data, auto_utc, warnings):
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
        if root:
            check_password("root", root, "root", warnings)
            self.users.SetCryptedRootPassword(crypt_password(root))
        else:
            self.users.ClearRootPassword()
        self.users.IsRootAccountLocked = not root
        self.users.Users = UserData.to_structure_list(users)
        require(self.users.CheckAdminUserExists(), "Configure an administrator or unlock root.")

        host = data.get("hostname", "") or self.default_host
        if host:
            require(*is_valid_hostname(host, local=True))
        self.net.Hostname = host
        zone = data["timezone"]
        require(zone in self.options["zones"], "Select an installed time zone.")
        self.tz.Timezone = zone
        self.tz.IsUTC = {"auto": auto_utc, "utc": True, "local": False}[data["rtc"]]
        self.tz.NTPEnabled = flag(data, "ntp")
        sources = []
        for server in data.get("servers", []):
            require(*is_valid_hostname(server))
            source = TimeSourceData()
            source.hostname = server
            sources.append(source)
        self.tz.TimeSources = TimeSourceData.to_structure_list(sources) if sources else self.default_sources

        require(data["language"] in self.options["locales"], "Selected locale is missing from Live.")
        self.loc.Language = data["language"]
        layouts = data["layouts"]
        require(layouts and set(layouts) <= set(self.options["layouts"]), "Unknown keyboard layout.")
        self.loc.XLayouts = layouts
        self.loc.LayoutSwitchOptions = ["grp:alt_shift_toggle"] if len(layouts) > 1 else self.default_switch
        self.loc.VirtualConsoleKeymap = ""
        run_preparation_task(LOCALIZATION.get_proxy(self.loc.PopulateMissingKeyboardConfigurationWithTask()))
        require(self.loc.VirtualConsoleKeymap, "No corresponding console keyboard map.")
        return self.current()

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
