#include "DeviceManager.h"
#include "CommonFunc.h"
#include "globals.h"

#include <QRegularExpression>
#include <QUuid>
#include <algorithm>

namespace {
constexpr qint64 SectorSize = 512;

EDisklabelType legacyLabel(const Device &device)
{
    const QString type = device.pttype.toLower();
    if (type == "gpt") {
        return EDisklabelType::GPT;
    }
    if (type == "dos" || type == "msdos") {
        return EDisklabelType::MsDos;
    }
    return EDisklabelType::Others;
}

QString legacyFilesystem(const Device &device)
{
    if (device.fs == "efi") {
        return QStringLiteral("vfat");
    }
    if (device.fs == "swap") {
        return gLinuxSwapFileSystem;
    }
    return device.fs;
}

int partitionIndex(const Device &device)
{
    static const QRegularExpression suffix(QStringLiteral("(\\d+)$"));
    const auto match = suffix.match(device.name);
    if (match.hasMatch()) {
        return match.captured(1).toInt();
    }
    const auto pathMatch = suffix.match(device.path);
    return pathMatch.hasMatch() ? pathMatch.captured(1).toInt() : -1;
}

SPartitionInfo freePartition(const SDeviceInfo &disk, qint64 start, qint64 end)
{
    SPartitionInfo part;
    part.id = QUuid::createUuid().toString();
    part.usage = ESpaceUsage::FREE;
    part.partitionType = EPartitionType::PartitionTypePrimary;
    part.device = disk.device;
    part.deviceSize = disk.size;
    part.startPoint = start;
    part.endPoint = end;
    part.sectorSize = disk.sectors;
    part.phySectorSize = disk.physectors;
    part.byteSize = qMax<qint64>(0, end + 1 - start) * disk.sectors;
    part.size = CommonFunc::bytesToM(part.byteSize);
    part.index = -1;
    part.isStartPoint = true;
    return part;
}

void appendFreeSpace(SDeviceInfo &disk, QList<SPartitionInfo> &parts)
{
    std::sort(parts.begin(), parts.end());
    const qint64 total = disk.sectors > 0 ? disk.byteSize / disk.sectors : 0;
    const qint64 reserve = CommonFunc::isUEFI() ? 34 : 3;
    qint64 cursor = reserve;
    QList<SPartitionInfo> result;
    for (const auto &part : std::as_const(parts)) {
        if (part.usage != ESpaceUsage::USE || part.endPoint < part.startPoint) {
            continue;
        }
        const qint64 end = qMin(part.startPoint - 1, total - reserve - 1);
        if (end >= cursor) {
            result.append(freePartition(disk, cursor, end));
        }
        cursor = qMax(cursor, part.endPoint + 1);
        result.append(part);
    }
    if (total - reserve - 1 >= cursor) {
        result.append(freePartition(disk, cursor, total - reserve - 1));
    }
    disk.freesize = 0;
    disk.freeByteSize = 0;
    for (const auto &part : std::as_const(result)) {
        if (part.usage == ESpaceUsage::FREE) {
            disk.freeByteSize += part.byteSize;
        }
    }
    disk.freesize = CommonFunc::bytesToM(disk.freeByteSize);
    parts = result;
}
}

DeviceManager *DeviceManager::instance()
{
    static DeviceManager manager;
    return &manager;
}

DeviceManager::DeviceManager(QObject *parent) : QObject(parent) {}

void DeviceManager::scanDevices(bool)
{
    // The catalog is refreshed by InstallerBridge from the Anaconda session.
    // Legacy callers only need to re-read the current snapshot.
    emit deviceChanged({});
}

void DeviceManager::scanUSBDevices(bool)
{
}

void DeviceManager::quitUSBScan()
{
}

void DeviceManager::setCatalog(const DeviceCatalog &catalog)
{
    m_catalog = catalog;
    m_idByPath.clear();
    m_pathByCatalogId.clear();
    QMap<SDeviceInfo, QList<SPartitionInfo>> devices;
    const DeviceCatalog &cat = m_catalog;

    for (const auto &node : cat.devices) {
        if (!node.path.isEmpty() && !node.id.isEmpty()) {
            m_idByPath.insert(node.path, node.id);
            m_pathByCatalogId.insert(node.id, node.path);
        }
    }

    for (const auto &disk : cat.devices) {
        if (!disk.disk || !cat.usable.contains(disk.id)) {
            continue;
        }
        SDeviceInfo info;
        info.device = disk.path;
        info.name = disk.model.trimmed().isEmpty() ? disk.path : disk.model;
        info.filesystem = disk.fs;
        info.mountPoint.clear();
        info.ptuuid = disk.uuid;
        info.byteSize = disk.bytes;
        info.size = CommonFunc::bytesToM(disk.bytes);
        info.sectors = SectorSize;
        info.physectors = SectorSize;
        info.type = legacyLabel(disk);
        info.isFormat = false;
        info.rota = false;
        info.isStartDevice = false;
        info.isVentoyDevice = false;
        info.isCrypt = false;
        const QString lower = (disk.path + QLatin1Char(' ') + disk.name).toLower();
        info.transporttype = lower.contains("nvme") ? QStringLiteral("nvme")
                            : lower.contains("usb") ? QStringLiteral("usb") : QStringLiteral("sata");

        QList<SPartitionInfo> parts;
        for (const auto &node : cat.devices) {
            if (node.disk || node.type != "partition") {
                continue;
            }
            const bool onDisk = node.disks.contains(disk.id)
                    || node.path.startsWith(disk.path);
            if (!onDisk) {
                continue;
            }
            SPartitionInfo part;
            part.id = node.id;
            part.partUuid = node.uuid;
            part.label = node.label;
            part.usage = ESpaceUsage::USE;
            part.partitionType = EPartitionType::PartitionTypePrimary;
            part.device = disk.path;
            part.path = node.path;
            part.index = partitionIndex(node);
            part.filesystem = legacyFilesystem(node);
            part.mountPoint.clear();
            part.byteSize = node.bytes;
            part.size = CommonFunc::bytesToM(node.bytes);
            part.availSize = node.bytes > 0 ? part.size : 0;
            part.sectorSize = SectorSize;
            part.phySectorSize = SectorSize;
            part.deviceSize = CommonFunc::bytesToM(disk.bytes);
            part.startPoint = node.start.toLongLong();
            part.endPoint = node.end.toLongLong();
            if (part.endPoint < part.startPoint) {
                part.startPoint = 0;
                part.endPoint = qMax<qint64>(0, node.bytes / SectorSize - 1);
            }
            part.isStartPoint = true;
            part.isEFIPartition = node.fs == "efi";
            part.isBiosBoot = node.fs == "biosboot";
            part.isMergeVG = false;
            part.isNeedFormat = false;
            part.isMountOnly = false;
            part.isStartDevicePart = false;
            part.isCanCrypt = false;
            part.isCrypt = node.fs == "luks" || node.encrypted;
            part.decryptStatus = node.encrypted;
            part.isCryptHeader = false;
            part.isNeedCryptHeader = false;
            if (part.isCrypt) {
                info.isCrypt = true;
                info.cryptPartPath = part.path;
            }
            parts.append(part);
        }
        appendFreeSpace(info, parts);
        devices.insert(info, parts);
    }

    m_devicesInfos = devices;
    m_lvmInfos.clear();
    m_usbDeviceInfos.clear();
}

QMap<SDeviceInfo, QList<SPartitionInfo>> DeviceManager::getDeviceInfos()
{
    return m_devicesInfos;
}

QMap<SVGInfo, QList<SLVMInfo>> DeviceManager::getLVMInfos()
{
    return m_lvmInfos;
}

QList<SDeviceInfo> DeviceManager::getUSBDeviceInfos()
{
    return m_usbDeviceInfos;
}

QString DeviceManager::catalogDiskIdForPath(const QString &path) const
{
    return m_idByPath.value(path);
}

QString DeviceManager::diskPathForCatalogId(const QString &id) const
{
    return m_pathByCatalogId.value(id);
}

QString DeviceManager::catalogIdForPath(const QString &path) const
{
    return m_idByPath.value(path);
}
