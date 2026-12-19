Name:           fedora-dde-installer
Version:        0.4.0
Release:        0.3%{?dist}
Summary:        Fedora Remix DDE graphical Live installer
License:        GPL-3.0-or-later AND GPL-2.0-or-later
URL:            https://github.com/Fedora-Remix-DDE/fedora-dde-installer
# Development snapshot. For a release, use an immutable tag archive instead.
Source0:        %{url}/archive/refs/heads/main/%{name}-main.tar.gz
ExclusiveArch:  x86_64 aarch64

BuildRequires:  cmake
BuildRequires:  gcc-c++
BuildRequires:  ninja-build
BuildRequires:  cmake(Qt6Core)
BuildRequires:  cmake(Qt6Gui)
BuildRequires:  cmake(Qt6Widgets)
BuildRequires:  cmake(Qt6Network)
BuildRequires:  cmake(Qt6Xml)
BuildRequires:  cmake(Qt6DBus)
BuildRequires:  cmake(Qt6Concurrent)
BuildRequires:  cmake(Qt6Test)
BuildRequires:  cmake(Qt6LinguistTools)
BuildRequires:  libicu-devel
BuildRequires:  patch
BuildRequires:  anaconda-core = 45.30-1%{?dist}
BuildRequires:  python3-gobject-base
# The in-memory Storage tests exercise actual Blivet factories. Minimal
# buildroots can omit python3-blivet's recommended plugins.
BuildRequires:  libblockdev-plugins-all
BuildRequires:  btrfs-progs
BuildRequires:  cryptsetup
BuildRequires:  dosfstools
BuildRequires:  e2fsprogs
BuildRequires:  xfsprogs
BuildRequires:  xkeyboard-config
BuildRequires:  tzdata
BuildRequires:  cmake(Dtk6Core)
BuildRequires:  cmake(Dtk6Log)
BuildRequires:  cmake(Dtk6Gui)
BuildRequires:  cmake(Dtk6Widget)
BuildRequires:  python3-devel
BuildRequires:  desktop-file-utils
Requires:       anaconda-core = 45.30-1%{?dist}
Requires:       python3-gobject-base
# Same storage plugin set as Fedora's anaconda-install-env-deps.
Requires:       libblockdev-plugins-all
Requires:       libblockdev-tools
Requires:       libblockdev-lvm-dbus
Requires:       udisks2-iscsi
Requires:       ntfsprogs
Requires:       f2fs-tools

Requires:       qt6-qtsvg
Requires:       %{_libdir}/qt6/plugins/platforms/libqwayland.so
Requires:       python3
Requires:       python3-langtable
Requires:       bash
Requires:       rsync
Requires:       util-linux
Requires:       udisks2
Requires:       shadow-utils
Requires:       authselect
Requires:       sudo
Requires:       polkit
Requires:       dracut
Requires:       dracut-config-rescue
Requires:       cryptsetup
# Fedora 45 ships this executable in systemd-udev, not a separate subpackage.
Requires:       /usr/bin/systemd-cryptsetup
Requires:       grub2-tools
Requires:       grub2-tools-extra
Requires:       grubby
Requires:       kmod
Requires:       efibootmgr
Requires:       policycoreutils
Requires:       selinux-policy-targeted
Requires:       dosfstools
Requires:       e2fsprogs
Requires:       parted
Requires:       xfsprogs
Requires:       btrfs-progs
Requires:       squashfs-tools
Requires:       tzdata
Requires:       kbd
Requires:       xkeyboard-config
Requires:       systemd
Requires:       systemd-udev
Requires:       zram-generator-defaults
Requires:       ddm >= 0.5.0-5
%ifarch x86_64
Requires:       grub2-efi-x64
Requires:       shim-x64
Requires:       grub2-pc
Requires:       grub2-pc-modules
%endif
%ifarch aarch64
Requires:       grub2-efi-aa64
Requires:       shim-aa64
%endif

%description
A Qt 6 and DTK 6 installer for Fedora Remix DDE Live images. Installs a
regular writable Fedora system and configures the user account, hostname,
timezone and keyboard in the same Live session before a user-initiated reboot.
This package does not install a first-boot account wizard or an immutable
system deployment backend.

%prep
%autosetup -n %{name}-main

%build
%cmake -GNinja -DFEDORA_DDE_BUILD_GUI=ON -DBUILD_TESTING=ON
%cmake_build

%install
%cmake_install
desktop-file-validate %{buildroot}%{_datadir}/applications/%{name}.desktop

%check
%ctest

%files
%license COPYING debian/copyright
%license engine/f45/COPYING.Anaconda
%doc README.md docs/BUILDING.md docs/FEDORA_ALIGNMENT.md UPSTREAM.md
%{_bindir}/%{name}
%{_bindir}/%{name}-launch
%{_libexecdir}/%{name}/
%{_datadir}/%{name}/
%{_datadir}/dsg/configs/org.fedoradde.installer/
%{_datadir}/applications/%{name}.desktop
%{_datadir}/icons/hicolor/256x256/apps/%{name}.png
%{_datadir}/polkit-1/actions/org.fedoradde.installer.policy

%changelog
* Sat Dec 19 2026 Fedora Remix DDE contributors - 0.4.0-0.3
- Restore the original DDE installer UI (language, full-disk/custom/advanced
  partition pages, account, region format, prepare, progress and completion)
  and drive it through the existing Anaconda session bridge.
- Keep Anaconda storage planning and execution for the restored partition UI,
  including preview confirmation, encryption and failure recovery.

* Fri Dec 18 2026 Fedora Remix DDE contributors - 0.4.0-0.2
- Preserve PKEXEC_UID, XDG_RUNTIME_DIR and the Live user's session bus so
  Anaconda reaches the installer session instead of failing in dbus-launch.
- Run groupadd, useradd, chpasswd and chage inside the target chroot so
  shadow-utils 4.20 applies the target SELinux labels on Fedora 45.
- Wait only for storage and payload startup threads; skip the DHCP wait for
  the local Live payload and expose early startup failures to the client.
- Make preview settings transactional and roll back Anaconda module state on
  failure; verify graphical.target before finishing the installation.

* Wed Dec 16 2026 Fedora Remix DDE contributors - 0.4.0-0.1
- Use one versioned Fedora 45 Anaconda Live runtime and an unprivileged Qt client.
- Require 600 MiB for EFI system partitions and 2560 MiB for a separate /boot.

* Sun Dec 13 2026 Fedora Remix DDE contributors - 0.3.0-0.12
- Launch the installer as a native Wayland client of the active Treeland session.
- Keep partition actions aligned with their mouse hit areas and wrap mode help in standard tooltips.

* Wed Dec 02 2026 Fedora Remix DDE contributors - 0.3.0-0.11
- Align partition row text with the current column geometry.
- Show the device path when a disk does not report a name.
- Report completed kernel steps during account configuration.

* Wed Dec 02 2026 Fedora Remix DDE contributors - 0.3.0-0.10
- Expand the partition pages and keep encryption instructions readable.
- Separate the completion actions and show copy and configuration progress.

* Tue Dec 01 2026 Fedora Remix DDE contributors - 0.3.0-0.9
- Validate the resulting mount table and keep an existing ESP without
  formatting for multi-boot installations.
- Enforce UEFI GPT, check efivars before partitioning, and reject busy
  selected disks.
- Use Fedora's LUKS discard/timeout options and keep encrypted swap and
  hibernation sizing explicit.

* Tue Dec 01 2026 Fedora Remix DDE contributors - 0.3.0-0.8
- Encrypt an optional disk swap partition with the same LUKS2 passphrase.
- Keep the encryption explanation visible on small displays and name the
  partition that blocks an encrypted layout.

* Tue Dec 01 2026 Fedora Remix DDE contributors - 0.3.0-0.7
- Use the Fedora Remix DDE display name in the installer and its helpers.

* Tue Dec 01 2026 Fedora Remix DDE contributors - 0.3.0-0.6
- Exit the installer with the non-cancellable Qt exit path.
- Refuse every quit request once installation has started.

* Tue Dec 01 2026 Fedora Remix DDE contributors - 0.3.0-0.5
- Size the installer to the output and enter fullscreen after it is mapped.

* Sun Nov 29 2026 Fedora Remix DDE contributors - 0.3.0-0.4
- Exclude zram swap from installation disks and keep single-disk encryption available.

* Fri Nov 27 2026 Fedora Remix DDE contributors - 0.3.0-0.3
- Isolate installer mounts before mounting target filesystems and runtime binds.
- Prevent target mounts leaking into Live service namespaces and holding LUKS open.

* Fri Nov 27 2026 Fedora Remix DDE contributors - 0.3.0-0.2
- Require Fedora's systemd-cryptsetup executable through its actual file provider.
- Keep the cryptsetup CLI and systemd-udev dependencies for encrypted installation.

* Fri Nov 27 2026 Fedora Remix DDE contributors - 0.3.0-0.1
- Add password-only LUKS2 installation for Btrfs, ext4 and XFS roots.
- Keep encryption secrets in sealed anonymous descriptors and reject plaintext data mounts.
- Generate and verify crypttab and initramfs, and close owned mappings on completion.
- Reserve encryption metadata while retaining payload-aware small-disk checks.

* Thu Nov 26 2026 Fedora Remix DDE contributors - 0.2.2-0.1
- Replace conservative disk limits with payload-aware checks and a 12 GiB root floor.
- Check retained filesystems before partitioning and actual free space before copying.

* Mon Nov 23 2026 Fedora Remix DDE contributors - 0.2.1-0.1
- Support an explicit read-only image profile for the SELinux-disabled test ISO.
- Validate the maintainer's DDM 5 password-login stack with an ISO-owned Fedora bridge.
- Keep enforcing SELinux and direct Fedora PAM checks as the default policy.

* Mon Nov 23 2026 Fedora Remix DDE contributors - 0.2.0-0.1
- Install a validated read-only Fedora Live base with Btrfs root/home and zram.
- Use Fedora kernel-install, rescue hooks, dracut and EFI configuration tools.
- Configure accounts and keyboards before final boot image generation.
- Require package-owned Fedora DDM PAM and preserve payload SELinux policy.
- Preserve existing homes, untouched disks and other systems' EFI fallback.

* Sun Nov 22 2026 Fedora Remix DDE contributors - 0.1.0-0.1
- Initial Fedora 45 Qt 6 / DTK 6 installer adaptation.
- Configure accounts in the installation session and use a writable root system.
