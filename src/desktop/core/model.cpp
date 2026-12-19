#include "model.h"

#include <QSet>
#include <algorithm>

QString methodKey(Method m)
{
    switch (m) {
    case Method::Free: return "free";
    case Method::Erase: return "erase";
    case Method::Reclaim: return "reclaim";
    case Method::Reinstall: return "reinstall";
    case Method::Manual: return "manual";
    case Method::Advanced: return "advanced";
    }
    Q_UNREACHABLE();
}

QString methodLabel(Method m)
{
    switch (m) {
    case Method::Free: return trDde("Use available free space", "仅使用空闲空间");
    case Method::Erase: return trDde("Erase all data on selected disks", "清空所选磁盘的全部数据");
    case Method::Reclaim: return trDde("Reclaim space and install", "回收空间后安装");
    case Method::Reinstall: return trDde("Reinstall and keep /home", "重装并保留 /home");
    case Method::Manual: return trDde("Assign existing mount points", "为现有设备分配挂载点");
    case Method::Advanced: return trDde("Create and edit volumes", "新建和编辑卷");
    }
    Q_UNREACHABLE();
}

QString actionKey(Action action)
{
    switch (action) {
    case Action::Mount: return "mount";
    case Action::Create: return "new";
    case Action::Shrink: return "shrink";
    case Action::Delete: return "delete";
    }
    Q_UNREACHABLE();
}

QList<Action> actionsFor(Method m)
{
    switch (m) {
    case Method::Manual: return {Action::Mount};
    case Method::Advanced: return {Action::Mount, Action::Create, Action::Delete};
    case Method::Reclaim: return {Action::Shrink, Action::Delete};
    default: return {};
    }
}

int Capacity::minimum(const QString &point) const
{
    if (point == "/")
        return root;
    if (point == "/boot")
        return boot;
    if (point == "/boot/efi")
        return esp;
    return 0;
}

bool Device::availableOn(const QStringList &selected) const
{
    return !protectedDevice && !disks.isEmpty() &&
           std::all_of(disks.begin(), disks.end(), [&](const auto &d) { return selected.contains(d); });
}

const Device *DeviceCatalog::find(const QString &id) const
{
    for (const auto &device : devices)
        if (device.id == id)
            return &device;
    return nullptr;
}

QStringList DeviceCatalog::automaticFormats() const
{
    QStringList result;
    for (const auto &fs : formats)
        if (fs == "ext2" || fs == "ext3" || fs == "ext4" || fs == "xfs")
            result << fs;
    return result;
}

QList<Device> DeviceCatalog::unlockable() const
{
    QList<Device> result;
    for (const auto &device : devices)
        if (device.fs == "luks" && device.availableOn(usable))
            result << device;
    return result;
}

void StorageDraft::reset(DeviceCatalog catalog)
{
    *this = StorageDraft{};
    devices = std::move(catalog);
    scheme = devices.schemes.value(0);
    if (!devices.suggested.isEmpty())
        select({devices.suggested});
}

QString StorageDraft::effectiveScheme() const
{
    if (mode == Method::Reinstall) {
        const auto *target = reinstallTarget();
        return target ? target->scheme : QString{};
    }
    return scheme;
}

bool StorageDraft::automatic() const
{
    return mode != Method::Manual && mode != Method::Advanced;
}

bool StorageDraft::usesEditor() const
{
    return !automatic() || mode == Method::Reclaim;
}

bool StorageDraft::canEncrypt() const
{
    return automatic() && mode != Method::Reinstall;
}

bool StorageDraft::canChooseBootLocation() const
{
    return automatic() && mode != Method::Reinstall && devices.rootBootSchemes.contains(scheme)
           && (!encrypt || devices.encryptedBoot);
}

bool StorageDraft::canChooseFormat() const
{
    return automatic() && mode != Method::Reinstall && (scheme == "PLAIN" || scheme == "LVM" || scheme == "LVM_THINP");
}

bool StorageDraft::needsPassphrase() const
{
    return (canEncrypt() && encrypt) || std::any_of(rows.cbegin(), rows.cend(), [](const auto &change) {
        return change.action == Action::Create && change.encrypt;
    });
}

void StorageDraft::discardUnusedKey()
{
    if (!needsPassphrase())
        clearSecrets();
}

void StorageDraft::clearSecrets()
{
    passphrase.clear();
    confirmation.clear();
}

bool StorageDraft::select(const QStringList &ids)
{
    if (disks == ids)
        return false;
    disks = ids;
    if (!disks.contains(boot))
        boot = disks.value(0);
    const bool discarded = !rows.isEmpty();
    rows.clear();
    discardUnusedKey();
    return discarded;
}

bool StorageDraft::setMethod(Method method)
{
    if (mode == method)
        return false;
    mode = method;
    const bool discarded = !rows.isEmpty();
    rows.clear();
    if (!canEncrypt())
        encrypt = false;
    if (!canChooseBootLocation())
        rootBoot = false;
    if (!automatic())
        hibernate = false;
    if (!canChooseFormat())
        filesystem.clear();
    discardUnusedKey();
    return discarded;
}

void StorageDraft::setScheme(const QString &value)
{
    if (scheme != value)
        filesystem.clear();
    scheme = value;
    if (!canChooseBootLocation())
        rootBoot = false;
}

void StorageDraft::setEncryption(bool value)
{
    encrypt = canEncrypt() && value;
    if (!canChooseBootLocation())
        rootBoot = false;
    discardUnusedKey();
}

const ExistingSystem *StorageDraft::reinstallTarget() const
{
    const ExistingSystem *result = nullptr;
    for (const auto &system : devices.systems) {
        if (!system.mounts.contains("/"))
            continue;
        if (result || !system.mounts.contains("/home") || !devices.schemes.contains(system.scheme))
            return nullptr;
        for (const auto &path : {"/", "/home", "/boot", "/boot/efi"}) {
            if (!system.mounts.contains(path))
                continue;
            const auto *node = devices.find(system.mounts.value(path));
            if (!node || !node->availableOn(disks))
                return nullptr;
        }
        result = &system;
    }
    return result;
}

void StorageDraft::clearChanges()
{
    rows.clear();
    discardUnusedKey();
}

int StorageDraft::replace(int index, StorageChange change)
{
    if (index < -1 || index >= rows.size() || !actionsFor(mode).contains(change.action))
        return -1;
    int position = index < 0 ? rows.size() : index;
    for (int i = rows.size() - 1; i >= 0; --i) {
        const auto &old = rows.at(i);
        if (i == index || (!change.id.isEmpty() && change.id == old.id) ||
            (!change.point.isEmpty() && change.point != "none" && change.point == old.point)) {
            rows.removeAt(i);
            if (i < position)
                --position;
        }
    }
    rows.insert(position, std::move(change));
    discardUnusedKey();
    return position;
}

void StorageDraft::remove(int index)
{
    if (index >= 0 && index < rows.size())
        rows.removeAt(index);
    discardUnusedKey();
}

QString StorageDraft::error() const
{
    if (disks.isEmpty() || !disks.contains(boot))
        return trDde("Select an installation disk and boot disk.", "请选择安装盘和引导盘。");
    for (const auto &id : disks) {
        const auto *disk = devices.find(id);
        if (!disk || !disk->disk || disk->protectedDevice || !devices.usable.contains(id))
            return trDde("Disk unavailable. Rescan storage.", "磁盘不可用，请重新扫描。");
    }
    if (mode == Method::Reinstall && !reinstallTarget())
        return trDde("No compatible root and separate home pair. Assign mount points manually.",
                     "没有唯一且可复用的根和独立家目录组合，请手动分配挂载点。");
    if (usesEditor() && rows.isEmpty())
        return trDde("Add a storage change first.", "请先添加存储变更。");
    if (!automatic() && std::none_of(rows.begin(), rows.end(), [](const auto &row) { return row.point == "/"; }))
        return trDde("Assign the root file system /.", "请指定根文件系统 /。");
    if (needsPassphrase() && (passphrase.isEmpty() || passphrase != confirmation))
        return trDde("Check the disk passphrases.", "请检查两次输入的磁盘口令。");
    return {};
}

void ProfileDraft::refresh(const SettingsChoices &choices)
{
    const auto pick = [](const QStringList &values, const QString &current, const QString &fallback) {
        if (values.contains(current))
            return current;
        if (values.contains(fallback))
            return fallback;
        return values.size() == 1 ? values.first() : QString();
    };
    const auto locale = initialized ? language : QLocale().name() + ".UTF-8";
    language = pick(choices.locales, locale, choices.locales.contains(choices.language)
                                             ? choices.language : "en_US.UTF-8");
    keyboard = pick(choices.layouts, keyboard, "us");
    if (!choices.layouts.contains(secondary))
        secondary.clear();
    zone = pick(choices.zones, initialized ? zone : choices.timezone,
                choices.zones.contains("Etc/UTC") ? "Etc/UTC" : "UTC");
    if (!initialized) {
        hostname = choices.hostname;
        ntp = choices.ntp;
        initialized = true;
    }
}

QString ProfileDraft::error(const SettingsChoices &choices) const
{
    if (user.isEmpty() || password.isEmpty() || password != confirmation || root != rootConfirmation)
        return trDde("Check the username and password confirmations.", "请检查用户名和两次输入的密码。");
    if (!admin && root.isEmpty())
        return trDde("Select Administrator or set a root password.", "请选择管理员或设置 root 密码。");
    if (!choices.locales.contains(language) || !choices.layouts.contains(keyboard) ||
        (!secondary.isEmpty() && !choices.layouts.contains(secondary)) || !choices.zones.contains(zone))
        return trDde("Select a locale, keyboard and time zone.", "请选择语言、键盘布局和时区。");
    return {};
}

void ProfileDraft::clearSecrets()
{
    password.clear();
    confirmation.clear();
    root.clear();
    rootConfirmation.clear();
}

bool InstallationPlan::hasValidTargets() const
{
    QSet<QString> ids;
    for (const auto &device : devices)
        ids.insert(device.id);
    if (selected.isEmpty() || !mounts.contains("/") || (efi && !mounts.contains("/boot/efi"))
        || bootDevice != mounts.value("/boot", mounts.value("/")))
        return false;
    for (const auto &id : mounts)
        if (!ids.contains(id))
            return false;
    return true;
}

bool InstallationPlan::matches(const StorageDraft &storage, const ProfileDraft &account) const
{
    const auto &catalog = storage.catalog();
    const auto *drive = catalog.find(storage.boot);
    if (!hasValidTargets() || !drive || drive->name != boot || storage.method() != method || efi != catalog.efi ||
        keepOrder != storage.keepOrder || required != catalog.required)
        return false;
    if (users.size() != 1 || users.first().name != account.user || users.first().admin != account.admin
        || rootLocked != account.root.isEmpty())
        return false;
    if (storage.rootBoot && mounts.contains("/boot"))
        return false;
    // Anaconda can add ancestor disks to SelectedDisks. DrivesToClear, however,
    // must correspond exactly to the whole disks explicitly selected for erase.
    QStringList expectedClear;
    for (const auto &id : storage.selected()) {
        auto *disk = catalog.find(id);
        if (!disk || !selected.contains(disk->name))
            return false;
        if (method == Method::Erase)
            expectedClear << disk->name;
    }
    if (clear.size() != expectedClear.size())
        return false;
    for (const auto &name : expectedClear)
        if (!clear.contains(name))
            return false;
    for (const auto &id : preserved)
        if (!catalog.find(id))
            return false;
    return true;
}
