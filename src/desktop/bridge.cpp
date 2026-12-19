#include "bridge.h"
#include "CommonFunc.h"
#include "DeviceManager.h"
#include "EncryptionSecret.h"
#include "PartitionOperateManager.h"
#include "PartitionFullDiskManager.h"
#include "PartitionSeniorManager.h"
#include "globals.h"

#include <QCoreApplication>
#include <QLocale>
#include <climits>
#include <QSet>
#include <algorithm>

namespace {
QString pick(bool zh, const char *en, const char *zhText)
{
    return QString::fromUtf8(zh ? zhText : en);
}

QString stripLocaleSuffix(QString code)
{
    code = code.trimmed();
    if (code.endsWith(".UTF-8", Qt::CaseInsensitive))
        code.chop(6);
    else if (code.endsWith(".utf8", Qt::CaseInsensitive))
        code.chop(5);
    if (code == "C" || code == "POSIX" || code.isEmpty())
        return QStringLiteral("en_US");
    return code;
}

bool legacyFsIsSwap(const QString &fs)
{
    return fs == "linux-swap" || fs == "swap";
}

bool legacyFsIsSpecial(const SPartitionInfo &part)
{
    const QString fs = part.filesystem.trimmed().toLower();
    return part.isBiosBoot || fs == "biosboot" || fs == "prepboot" || legacyFsIsSwap(fs);
}

QString legacyPoint(const SPartitionInfo &part)
{
    if (legacyFsIsSpecial(part))
        return QStringLiteral("none");
    QString point = part.mountPoint.trimmed();
    if (point == "swap")
        return QStringLiteral("none");
    return point;
}

QString anacondaFilesystem(const SPartitionInfo &part, const QString &point,
                           const DeviceCatalog &catalog)
{
    QString fs = part.filesystem.trimmed().toLower();
    if (part.isBiosBoot || fs == "biosboot" || fs == "prepboot") {
        fs = catalog.efi ? QStringLiteral("biosboot") : QStringLiteral("biosboot");
    } else if (legacyFsIsSwap(fs)) {
        fs = QStringLiteral("swap");
    } else if (fs == "vfat") {
        if (point == "/boot/efi" || part.isEFIPartition)
            fs = QStringLiteral("efi");
        else if (!catalog.formats.contains("vfat") && catalog.formats.contains("efi"))
            fs = QStringLiteral("efi");
    }
    if (fs.isEmpty() && part.label == "BIOS-BOOT")
        fs = QStringLiteral("biosboot");
    return fs;
}

bool samePartitionState(const SPartitionInfo &before, const SPartitionInfo &after)
{
    return before.filesystem == after.filesystem
            && before.mountPoint == after.mountPoint
            && before.isNeedFormat == after.isNeedFormat
            && before.isMountOnly == after.isMountOnly
            && before.isCrypt == after.isCrypt;
}

bool layoutNeedsPassphrase(const StorageDraft &draft)
{
    if (draft.needsPassphrase())
        return true;
    for (const auto &row : draft.changes())
        if (row.encrypt)
            return true;
    return false;
}

void assignPassphrase(StorageDraft &draft, QString &error)
{
    if (!layoutNeedsPassphrase(draft))
        return;
    QByteArray secret;
    if (!EncryptionSecret::copy(secret) || secret.isEmpty()) {
        error = QCoreApplication::translate("InstallerBridge",
                                            "Enter the disk encryption passphrase before continuing.");
        return;
    }
    const QString passphrase = QString::fromUtf8(secret);
    EncryptionSecret::wipe(secret);
    draft.passphrase = passphrase;
    draft.confirmation = passphrase;
}
}

InstallerBridge *InstallerBridge::instance()
{
    static InstallerBridge bridge;
    return &bridge;
}

InstallerBridge::InstallerBridge(QObject *parent) : QObject(parent)
{
    connect(&flow, &WizardController::changed, this, &InstallerBridge::onControllerChanged);
}

bool InstallerBridge::isReady() const
{
    return flow.state() == SessionState::Ready || flow.state() == SessionState::Reviewing;
}

const DeviceCatalog *InstallerBridge::catalog() const
{
    if (flow.state() == SessionState::Ready || flow.state() == SessionState::Reviewing)
        return &flow.storage().catalog();
    return nullptr;
}

bool InstallerBridge::isPreviewReady() const
{
    return flow.state() == SessionState::Reviewing && flow.plan() && !flow.busy();
}

bool InstallerBridge::isInstalling() const
{
    return flow.state() == SessionState::Installing;
}

bool InstallerBridge::isComplete() const
{
    return flow.state() == SessionState::Succeeded;
}

bool InstallerBridge::isFailed() const
{
    return flow.state() == SessionState::Failed || flow.state() == SessionState::Disconnected;
}

QString InstallerBridge::failureMessage() const
{
    const auto &p = flow.progress();
    if (!p.problem.isEmpty())
        return p.problem;
    if (!flow.notice().isEmpty())
        return flow.notice();
    return QCoreApplication::translate("InstallerBridge",
                                       "Installation did not complete. Check /tmp/anaconda.log.");
}

int InstallerBridge::progressPercent() const
{
    const auto &p = flow.progress();
    if (p.steps <= 0)
        return 0;
    return qBound(0, p.step * 100 / p.steps, 100);
}

QString InstallerBridge::progressLabel() const
{
    const auto &p = flow.progress();
    if (!p.message.isEmpty())
        return p.message;
    return QCoreApplication::translate("InstallerBridge", "Installing");
}

QString InstallerBridge::questionText() const
{
    return flow.progress().question;
}

QString InstallerBridge::questionId() const
{
    return flow.progress().questionId;
}

QString InstallerBridge::planSummary() const
{
    const auto *plan = flow.plan();
    if (!plan)
        return {};
    const bool zh = CommonFunc::getSettingsString("DI_LOCALE").startsWith("zh");
    const auto &catalog = flow.storage().catalog();
    QStringList lines;
    QHash<QString, const Device *> after;
    for (const auto &node : catalog.devices)
        after.insert(node.id, &node);
    auto describe = [](const Device &d) {
        QStringList parts{d.id, d.path, d.type, d.fs, d.label,
                          QLocale().formattedDataSize(d.bytes), d.model, d.serial};
        parts.removeAll("");
        return parts.join("  ·  ");
    };
    lines << (plan->efi ? QStringLiteral("UEFI") : QStringLiteral("BIOS"))
             + QStringLiteral("  ·  ") + methodLabel(plan->method)
             + pick(zh, "  ·  Boot disk ", "  ·  引导盘 ") + plan->boot
             + pick(zh, "  ·  Boot files ", "  ·  启动文件 ") + plan->bootDevice;
    if (plan->keepOrder)
        lines << pick(zh, "Keep firmware boot order", "保留固件启动顺序");
    lines << pick(zh, "Available / required   ", "可用空间 / 镜像需求   ")
             + QLocale().formattedDataSize(plan->available) + " / "
             + QLocale().formattedDataSize(plan->required);
    if (!plan->warnings.isEmpty()) {
        lines << "" << pick(zh, "Warnings", "警告") << plan->warnings;
    }
    lines << "" << pick(zh, "Selected disks", "所选磁盘");
    for (const auto &disk : catalog.devices) {
        if (disk.disk && plan->selected.contains(disk.name))
            lines << (plan->clear.contains(disk.name) ? pick(zh, "ERASE  ", "清空  ") : QString())
                     + describe(disk);
    }
    lines << "" << pick(zh, "Changes in execution order", "设备与文件系统变更");
    for (const auto &a : plan->actions) {
        lines << a.action.toUpper() + " " + a.type + "  ·  " + a.id + "  ·  " + a.name + "  "
                 + a.format + "  " + QLocale().formattedDataSize(a.bytes) + "  " + a.point
                 + "   [" + a.disks + "]";
        const auto *before = catalog.find(a.id);
        if (before && a.action != "create")
            lines << "    " + describe(*before);
        const auto *n = a.action == "destroy" ? before : after.value(a.id);
        if (n && !n->start.isEmpty())
            lines << pick(zh, "    Sectors ", "    扇区 ") + n->start + " – " + n->end;
    }
    lines << "" << pick(zh, "Final mount points", "最终挂载表");
    for (auto [point, id] : plan->mounts.asKeyValueRange()) {
        const auto *device = after.value(id);
        if (!device)
            continue;
        lines << point + "    " + describe(*device)
                     + (device->encrypted ? pick(zh, " · Encrypted", " · 已加密") : QString());
        if (!device->options.isEmpty())
            lines << "    " + device->options;
    }
    for (const auto &node : plan->devices) {
        if (node.stage1)
            lines << pick(zh, "Boot loader  ", "引导器  ") + describe(node);
        if (node.swap)
            lines << "swap    " + describe(node);
    }
    lines << "" << pick(zh, "Retained devices", "保留的设备");
    for (const auto &id : plan->preserved)
        if (const auto *node = catalog.find(id))
            lines << describe(*node);
    lines << pick(zh,
                  "Retaining a file system still allows changes to system files, user home ownership, "
                  "the kernel, GRUB, BLS, EFI/fedora and firmware boot entries. Back up important data.",
                  "保留文件系统仍可能修改系统文件、家目录属主、内核、GRUB、BLS、EFI/fedora 与固件启动项。请备份重要数据。");
    lines << "" << pick(zh, "System settings", "系统设置");
    for (const auto &user : plan->users)
        lines << user.name + (user.admin ? "  (wheel)" : "");
    lines << (plan->rootLocked ? pick(zh, "root locked", "root 已锁定")
                               : pick(zh, "root enabled", "root 已启用"))
          << plan->hostname + "    " + plan->interfaces.join(", ")
          << plan->language + "    " + plan->layouts.join(", ") + "    TTY " + plan->console
          << plan->timezone + (plan->utc ? "   RTC UTC" : "   RTC local")
                 + (plan->ntp ? "   NTP " + plan->servers.join(" ")
                              : pick(zh, "   NTP off", "   NTP 关闭"));
    return lines.join('\n');
}

QString InstallerBridge::prepareMessage() const
{
    const bool zh = CommonFunc::getSettingsString("DI_LOCALE").startsWith("zh");
    const auto state = flow.state();
    if (state == SessionState::Reviewing) {
        if (flow.busy())
            return pick(zh, "Waiting for Anaconda…", "正在等待 Anaconda…");
        return planSummary();
    }
    if (state == SessionState::Starting)
        return pick(zh, "Starting Anaconda and scanning storage…", "正在启动 Anaconda 并扫描存储设备…");
    if (state == SessionState::Ready) {
        if (flow.busy())
            return pick(zh, "Waiting for Anaconda…", "正在等待 Anaconda…");
        return flow.notice().isEmpty()
                ? pick(zh, "Preparing the installation plan…", "正在生成安装方案…")
                : flow.notice();
    }
    return flow.notice();
}

QString InstallerBridge::localeForAnaconda(const QString &legacyCode, const DeviceCatalog &catalog)
{
    const QString code = legacyCode.trimmed();
    if (code.isEmpty())
        return {};
    const QString base = stripLocaleSuffix(code);
    const QStringList &available = catalog.settings.locales;
    if (available.contains(code))
        return code;
    for (const QString &candidate : {base + ".UTF-8", base + ".utf8", base}) {
        if (available.contains(candidate))
            return candidate;
    }
    for (const QString &value : available) {
        if (value == base || value.startsWith(base + "."))
            return value;
    }
    return {};
}

void InstallerBridge::seedFromCatalog()
{
    auto &catalog = flow.storage().catalog();
    DeviceManager::instance()->setCatalog(catalog);
    PartitionOperateManager::instance()->setDeviceInfo(DeviceManager::instance()->getDeviceInfos());
    PartitionOperateManager::instance()->setLVMInfo(DeviceManager::instance()->getLVMInfos());

    CommonFunc::setSettingsValue("DI_BOOTLOADER_IS_EFI", catalog.efi ? "true" : "false");
    CommonFunc::setSettingsValue("DI_ROOTA_SIZE_CONFIG", catalog.capacity.root);
    CommonFunc::setSettingsValue("DI_BOOT_SIZE_CONFIG", catalog.capacity.boot);
    CommonFunc::setSettingsValue("DI_EFI_SIZE_CONFIG", catalog.capacity.esp);
    CommonFunc::setSettingsValue("DI_EFI_REUSE_MIN_SIZE_CONFIG", catalog.capacity.esp);
    CommonFunc::setSettingsValue("DI_DATA_MIN_SIZE_CONFIG", catalog.capacity.data);
    CommonFunc::setSettingsValue("DI_PERSISTENT_SIZE_CONFIG", catalog.capacity.data);
    CommonFunc::setSettingsValue("DI_IS_ENABLE_NTP", catalog.settings.ntp);
    CommonFunc::setSettingsValue("DI_DEVICE_MIN_SIZE_CONFIG", 14);
    CommonFunc::setSettingsValue("DI_VALID_DEVICE_MIN_SIZE_CONFIG", 14);

    if (!languageChosen) {
        const QString legacy = stripLocaleSuffix(catalog.settings.language);
        if (!legacy.isEmpty())
            CommonFunc::setSettingsValue("DI_LOCALE", legacy);
        if (!catalog.settings.layouts.isEmpty()) {
            const QString layout = catalog.settings.layouts.contains("us")
                    ? QStringLiteral("us") : catalog.settings.layouts.first();
            CommonFunc::setSettingsValue("DI_LAYOUT", layout);
            CommonFunc::setSettingsValue("DI_LAYOUT_VARIANT", QString());
        }
        if (!catalog.settings.zones.isEmpty()) {
            QString zone = catalog.settings.timezone;
            if (zone.isEmpty())
                zone = catalog.settings.zones.contains("Etc/UTC")
                        ? QStringLiteral("Etc/UTC") : catalog.settings.zones.first();
            CommonFunc::setSettingsValue("DI_TIMEZONE", zone);
        }
        CommonFunc::setSettingsValue("DI_REGION_FORMAT_LOCALE", legacy);
        if (!legacy.isEmpty())
            emit languageChanged(legacy);
    }
    catalogSeeded = true;
}

void InstallerBridge::onControllerChanged()
{
    const auto state = flow.state();
    auto &workflow = CommonFunc::installWorkflow();
    if (state == SessionState::Installing && workflow.stage() == InstallWorkflow::Stage::Selection)
        workflow.beginInstall();
    else if (state == SessionState::Succeeded) {
        if (workflow.stage() == InstallWorkflow::Stage::Selection)
            workflow.beginInstall();
        if (workflow.stage() == InstallWorkflow::Stage::Installing)
            workflow.installationSucceeded();
        if (workflow.stage() == InstallWorkflow::Stage::AwaitingUser)
            workflow.beginConfiguration();
        if (workflow.stage() == InstallWorkflow::Stage::Configuring)
            workflow.configurationSucceeded();
    } else if (state == SessionState::Failed || state == SessionState::Disconnected) {
        if (workflow.stage() == InstallWorkflow::Stage::Installing)
            workflow.installationFailed();
        else if (workflow.stage() == InstallWorkflow::Stage::Configuring)
            workflow.configurationFailed();
    }
    if (flow.scanId() != appliedScan) {
        appliedScan = flow.scanId();
        if (state == SessionState::Ready && !flow.scanId().isEmpty()) {
            seedFromCatalog();
            emit catalogChanged();
        } else if (flow.scanId().isEmpty() && catalogSeeded) {
            catalogSeeded = false;
        }
    } else if (state == SessionState::Ready && !catalogSeeded && !flow.scanId().isEmpty()) {
        seedFromCatalog();
        emit catalogChanged();
    }
    if (flow.notice() != lastNotice) {
        lastNotice = flow.notice();
        emit errorChanged(lastNotice);
    }
    emit stateChanged();
    emit progressChanged();
    emit previewChanged();
    emit questionChanged();
}

void InstallerBridge::applyLanguage(const QString &locale)
{
    languageChosen = true;
    CommonFunc::setSettingsValue("DI_LOCALE", locale);
    emit languageChanged(locale);
}

void InstallerBridge::applyRegion(const QString &locale, const QString &layout, const QString &variant,
                                  const QString &timezone, const QString &regionLocale)
{
    languageChosen = true;
    regionChosen = true;
    CommonFunc::setSettingsValue("DI_LOCALE", locale);
    CommonFunc::setSettingsValue("DI_LAYOUT", layout);
    CommonFunc::setSettingsValue("DI_LAYOUT_VARIANT", variant);
    CommonFunc::setSettingsValue("DI_TIMEZONE", timezone);
    CommonFunc::setSettingsValue("DI_LOCALTIME", timezone);
    CommonFunc::setSettingsValue("DI_REGION_FORMAT_LOCALE", regionLocale);
    CommonFunc::setSettingsValue("DI_REGION_FORMAT_LOCALE_SET", regionLocale + ".UTF-8");
    emit languageChanged(locale);
}

bool InstallerBridge::applyAccount(const QString &user, const QString &password, const QString &confirmation,
                                   const QString &root, const QString &rootConfirmation,
                                   const QString &hostname, const QString &avatar, bool quickLogin)
{
    if (user.trimmed().isEmpty() || password.isEmpty() || password != confirmation
            || root != rootConfirmation || hostname.trimmed().isEmpty())
        return false;
    CommonFunc::setSettingsValue("DI_USERNAME", user.trimmed());
    CommonFunc::setSettingsValue("DI_HOSTNAME", hostname.trimmed());
    CommonFunc::setSettingsValue("DI_PASSWORD", password);
    CommonFunc::setSettingsValue("DI_ROOT_PASSWORD", root);
    CommonFunc::setSettingsValue("DI_AVATAR", avatar);
    CommonFunc::setSettingsValue("DI_QUICK_LOGIN", quickLogin);
    CommonFunc::setSettingsValue("DI_PASSWORD_ENCRYPTION_CONFIG", false);
    return true;
}

bool InstallerBridge::syncProfile(QString &error)
{
    auto &profile = flow.profile();
    const auto &catalog = flow.storage().catalog();
    const QString languageCode = CommonFunc::getSettingsString("DI_LOCALE");
    const QString language = localeForAnaconda(languageCode, catalog);
    if (language.isEmpty()) {
        error = QCoreApplication::translate("InstallerBridge",
                "The selected language is not available in this Live image.");
        return false;
    }
    QString layout = CommonFunc::getSettingsString("DI_LAYOUT").trimmed();
    const QString variant = CommonFunc::getSettingsString("DI_LAYOUT_VARIANT").trimmed();
    if (layout.isEmpty())
        layout = catalog.settings.layouts.contains("us") ? QStringLiteral("us")
                                                          : catalog.settings.layouts.value(0);
    if (!catalog.settings.layouts.contains(layout)) {
        if (!variant.isEmpty() && catalog.settings.layouts.contains(variant))
            layout = variant;
        else if (catalog.settings.layouts.contains("us"))
            layout = QStringLiteral("us");
        else
            layout = catalog.settings.layouts.value(0);
    }
    QString zone = CommonFunc::getSettingsString("DI_TIMEZONE").trimmed();
    if (zone.isEmpty())
        zone = catalog.settings.timezone;
    if (!catalog.settings.zones.contains(zone)) {
        if (zone == "UTC" && catalog.settings.zones.contains("Etc/UTC"))
            zone = QStringLiteral("Etc/UTC");
        else if (!catalog.settings.timezone.isEmpty()
                 && catalog.settings.zones.contains(catalog.settings.timezone))
            zone = catalog.settings.timezone;
        else if (!catalog.settings.zones.isEmpty())
            zone = catalog.settings.zones.first();
    }

    profile.language = language;
    profile.keyboard = layout;
    profile.secondary.clear();
    profile.zone = zone;
    profile.clock = QStringLiteral("auto");
    profile.ntp = CommonFunc::getSettingsBool("DI_IS_ENABLE_NTP");
    profile.servers.clear();
    profile.user = CommonFunc::getSettingsString("DI_USERNAME").trimmed();
    profile.password = CommonFunc::getSettingsString("DI_PASSWORD");
    profile.confirmation = profile.password;
    profile.root = CommonFunc::getSettingsString("DI_ROOT_PASSWORD");
    profile.rootConfirmation = profile.root;
    profile.hostname = CommonFunc::getSettingsString("DI_HOSTNAME").trimmed();
    profile.admin = true;
    if (profile.hostname.isEmpty()) {
        error = QCoreApplication::translate("InstallerBridge",
                "Enter a computer name before continuing.");
        return false;
    }
    const QString validation = profile.error(catalog.settings);
    if (!validation.isEmpty()) {
        error = validation;
        return false;
    }
    return true;
}

bool InstallerBridge::buildStorageLayout(QString &error)
{
    auto &draft = flow.storage();
    const auto &catalog = draft.catalog();
    const int mode = CommonFunc::getSettingsInt("DI_PARTITION_TYPE");
    if (mode == FullDiskMode || mode == Cryptsetup || mode == SaveData || mode == LvmFullDisk) {
        SDeviceInfo target = PartitionFullDiskManager::instance()->getSystemDev();
        if (target.device.isEmpty()) {
            const auto current = PartitionOperateManager::instance()->getCurrentDeviceInfo();
            for (auto it = current.cbegin(); it != current.cend(); ++it) {
                if (it.key().isFormat) {
                    target = it.key();
                    break;
                }
            }
        }
        if (target.device.isEmpty()) {
            error = QCoreApplication::translate("InstallerBridge",
                                                "Select an installation disk first.");
            return false;
        }
        const QString diskId = DeviceManager::instance()->catalogDiskIdForPath(target.device);
        if (diskId.isEmpty() || !catalog.usable.contains(diskId)) {
            error = QCoreApplication::translate("InstallerBridge",
                                                "The selected disk is no longer available.");
            return false;
        }
        const QString selectedFs = CommonFunc::fullDiskFilesystem();
        QString scheme;
        QString filesystem;
        if (selectedFs == "btrfs") {
            if (!catalog.schemes.contains("BTRFS")) {
                error = QCoreApplication::translate(
                        "InstallerBridge",
                        "Btrfs is not available in this Live image. Choose XFS or ext4.");
                return false;
            }
            scheme = QStringLiteral("BTRFS");
        } else {
            if (!catalog.schemes.contains("PLAIN") || !catalog.formats.contains(selectedFs)) {
                error = QCoreApplication::translate(
                        "InstallerBridge",
                        "The selected file system is not available in this Live image.");
                return false;
            }
            scheme = QStringLiteral("PLAIN");
            filesystem = selectedFs;
        }
        draft.clearChanges();
        draft.select({diskId});
        draft.setMethod(Method::Erase);
        draft.setScheme(scheme);
        draft.filesystem = filesystem;
        draft.rootBoot = false;
        draft.hibernate = false;
        draft.keepOrder = false;
        draft.boot = diskId;
        const bool encrypted = target.isCrypt
                || PartitionSeniorManager::instance()->rootEncryptionEnabled();
        draft.setEncryption(encrypted);
        if (encrypted) {
            assignPassphrase(draft, error);
            if (!error.isEmpty())
                return false;
        } else {
            draft.clearSecrets();
        }
        return true;
    }
    if (mode == CustomMode || mode == AdvancedMode)
        return buildAdvancedLayout(error);
    error = QCoreApplication::translate("InstallerBridge", "Unsupported partitioning method.");
    return false;
}

bool InstallerBridge::buildAdvancedLayout(QString &error)
{
    auto &draft = flow.storage();
    const auto &catalog = draft.catalog();
    const auto available = PartitionOperateManager::instance()->getAvailableDeviceInfo();
    const auto current = PartitionOperateManager::instance()->getCurrentDeviceInfo();
    struct Row {
        StorageChange change;
        QString diskId;
    };
    QList<Row> rows;
    QSet<QString> deleted;
    QSet<QString> selectedDisks;
    auto addRow = [&](const StorageChange &change, const QString &diskId) {
        rows.append({change, diskId});
        if (!diskId.isEmpty())
            selectedDisks.insert(diskId);
    };
    auto createRow = [&](const SPartitionInfo &part, const QString &diskId) {
        const QString point = legacyPoint(part);
        StorageChange row;
        row.action = Action::Create;
        row.type = catalog.types.contains("PARTITION") ? QStringLiteral("PARTITION")
                                                       : catalog.types.value(0);
        row.fs = anacondaFilesystem(part, point, catalog);
        row.point = point;
        row.mib = int(qBound<qint64>(1, part.size, qint64(INT_MAX)));
        row.format = true;
        row.encrypt = part.isCrypt && point != "/boot" && point != "/boot/efi";
        addRow(row, diskId);
    };
    auto deleteRow = [&](const SPartitionInfo &part, const QString &diskId) {
        if (part.id.isEmpty() || !catalog.find(part.id))
            return;
        StorageChange row;
        row.action = Action::Delete;
        row.id = part.id;
        addRow(row, diskId);
        deleted.insert(part.id);
    };
    auto mountRow = [&](const SPartitionInfo &part, const QString &diskId) {
        const QString point = legacyPoint(part);
        StorageChange row;
        row.action = Action::Mount;
        row.id = part.id;
        row.fs = anacondaFilesystem(part, point, catalog);
        row.point = point;
        row.format = part.isNeedFormat && !part.isMountOnly;
        row.options.clear();
        addRow(row, diskId);
    };

    for (auto it = available.cbegin(); it != available.cend(); ++it) {
        const SDeviceInfo &availDev = it.key();
        const QList<SPartitionInfo> &availParts = it.value();
        auto curIter = current.cbegin();
        bool foundCurrent = false;
        for (; curIter != current.cend(); ++curIter) {
            if (curIter.key().device == availDev.device) {
                foundCurrent = true;
                break;
            }
        }
        if (!foundCurrent)
            continue;
        const SDeviceInfo &currDev = curIter.key();
        const QList<SPartitionInfo> &currParts = curIter.value();
        const QString diskId = DeviceManager::instance()->catalogDiskIdForPath(availDev.device);
        if (diskId.isEmpty() || !catalog.usable.contains(diskId))
            continue;

        QHash<QString, SPartitionInfo> availById;
        for (const auto &part : availParts)
            if (part.usage == ESpaceUsage::USE)
                availById.insert(part.id, part);
        QHash<QString, SPartitionInfo> currById;
        for (const auto &part : currParts)
            if (part.usage == ESpaceUsage::USE)
                currById.insert(part.id, part);
        const bool formatted = currDev.isFormat;

        if (formatted) {
            for (const auto &part : availParts)
                if (part.usage == ESpaceUsage::USE)
                    deleteRow(part, diskId);
            for (const auto &part : currParts)
                if (part.usage == ESpaceUsage::USE && !availById.contains(part.id))
                    createRow(part, diskId);
            continue;
        }

        for (const auto &part : availParts) {
            if (part.usage != ESpaceUsage::USE || currById.contains(part.id))
                continue;
            deleteRow(part, diskId);
        }
        for (const auto &part : currParts) {
            if (part.usage != ESpaceUsage::USE)
                continue;
            if (!availById.contains(part.id)) {
                createRow(part, diskId);
                continue;
            }
            const auto &original = availById.value(part.id);
            if (samePartitionState(original, part))
                continue;
            const QString point = legacyPoint(part);
            const bool special = legacyFsIsSpecial(part);
            if (!special && point.isEmpty())
                continue;
            if (part.isNeedFormat && part.isCrypt) {
                if (!deleted.contains(part.id))
                    deleteRow(original, diskId);
                createRow(part, diskId);
            } else {
                mountRow(part, diskId);
            }
        }
    }

    if (rows.isEmpty() || !deleted.isEmpty() && rows.size() == deleted.size()) {
        error = QCoreApplication::translate("InstallerBridge",
                                            "Add a root partition and finish the partition layout first.");
        return false;
    }
    QString bootDisk;
    for (const auto &row : rows) {
        if (row.change.action == Action::Delete)
            continue;
        if (row.change.point == "/boot/efi") {
            bootDisk = row.diskId;
            break;
        }
        if (row.change.point == "/boot")
            bootDisk = row.diskId;
        else if (row.change.point == "/" && bootDisk.isEmpty())
            bootDisk = row.diskId;
    }
    if (bootDisk.isEmpty()) {
        for (const auto &row : rows) {
            if (row.change.action != Action::Delete && row.change.point == "/") {
                bootDisk = row.diskId;
                break;
            }
        }
    }
    if (bootDisk.isEmpty() || !selectedDisks.contains(bootDisk)) {
        error = QCoreApplication::translate("InstallerBridge",
                                            "Assign a root file system before continuing.");
        return false;
    }

    const QStringList disks = QStringList(selectedDisks.cbegin(), selectedDisks.cend());
    draft.clearChanges();
    draft.select(disks);
    draft.setMethod(Method::Advanced);
    draft.setScheme(catalog.schemes.value(0));
    draft.setEncryption(false);
    draft.rootBoot = false;
    draft.hibernate = false;
    draft.keepOrder = false;
    draft.filesystem.clear();
    draft.boot = bootDisk;
    draft.clearChanges();
    for (const auto &row : rows) {
        if (draft.replace(-1, row.change) < 0) {
            error = QCoreApplication::translate("InstallerBridge",
                                                "The partition layout cannot be represented by Anaconda.");
            return false;
        }
    }
    assignPassphrase(draft, error);
    if (!error.isEmpty())
        return false;
    if (const auto localError = draft.error(); !localError.isEmpty()) {
        error = localError;
        return false;
    }
    return true;
}

void InstallerBridge::requestPreview()
{
    if (flow.busy())
        return;
    QString error;
    if (!buildStorageLayout(error) || !syncProfile(error)) {
        flow.report(error);
        return;
    }
    flow.report({});
    flow.requestPreview();
}

bool InstallerBridge::requestCommit()
{
    if (flow.busy() || flow.state() != SessionState::Reviewing || !flow.plan())
        return false;
    return flow.commitPreview();
}

void InstallerBridge::requestBackFromPreview()
{
    if (flow.busy())
        return;
    if (flow.state() == SessionState::Reviewing)
        flow.back();
    else
        flow.report({});
}

void InstallerBridge::requestRescan()
{
    flow.rescan();
}

void InstallerBridge::requestUnlock(const QString &id, const QString &password)
{
    flow.unlock({id, password});
}

void InstallerBridge::answerQuestion(bool answer)
{
    flow.answer(answer);
}

void InstallerBridge::requestClose(bool restart, bool discard)
{
    flow.close(discard, restart);
}

void InstallerBridge::requestQuit()
{
    if (!flow.mayClose())
        return;
    if (flow.hasDraft())
        flow.close(true, false);
    else
        flow.close(false, false);
}
