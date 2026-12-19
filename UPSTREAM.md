# Upstream and project identity

Fedora Remix DDE Installer is maintained for the Fedora-DDE-Remix project.
Its executable and package name is `fedora-dde-installer`.

The initial source is
<https://github.com/guanzi008/deepin-installer-reborn>, at commit
`3eaf0a53561673c5f07fafba292a66fae64ee75f` (the upstream `main` reviewed for this port).
That project derives from Deepin's installer. The original source copyright
notices and upstream history are retained; `debian/copyright` records the
upstream attribution. The C++ source notices specify GPL version 3 or later;
the GPL version 3 license text is in `COPYING`.

The 0.4 frontend restores the original DDE installer UI from f7394a1
(language, partition, account, region-format, prepare, progress and
completion pages, DDE/DTK widgets, icons, slides and translation catalogs)
and drives it through src/desktop/bridge.cpp with Fedora 45 Anaconda.
The legacy 0.3 partition JSON, standalone parted helper, hook scripts and
target configuration executor are not used for installation.

Fedora 45 anaconda-core 45.30-1.fc45 provides the Live installer runtime.
The package build applies the private patches in engine/f45 to files from
that RPM. Upstream reference for the backports is the local Anaconda tree
at 72d462d500b1f955f28bf0e694917b96d3de6685. See engine/f45/COPYING.Anaconda
and the notices in the Anaconda sources for their license terms.

The application icon in `configs/branding/fedora-dde-installer.png` was created
for this project with the built-in image generation tool. It is a blue/cyan
geometric D-shaped installation mark with a downward arrow, on transparency.
The unmodified asset is installed in the hicolor icon theme. Fedora Remix
DDE is a community project independent of Fedora and Red Hat.
