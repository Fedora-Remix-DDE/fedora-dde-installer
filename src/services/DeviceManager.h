#ifndef DEVICEMANAGER_H
#define DEVICEMANAGER_H

#include "core/model.h"
#include "structs.h"

#include <QMap>
#include <QObject>
#include <QString>

// Presents the Anaconda device catalog to the restored DDE installer UI
// through the legacy data model. The actual device probing and all writes
// remain in the privileged Anaconda session; this class never scans or
// modifies a block device.
class DeviceManager : public QObject
{
    Q_OBJECT

public:
    static DeviceManager *instance();

    void setCatalog(const DeviceCatalog &catalog);
    const DeviceCatalog &catalog() const { return m_catalog; }

    void scanDevices(bool start);
    void scanUSBDevices(bool start);

    QMap<SDeviceInfo, QList<SPartitionInfo>> getDeviceInfos();
    QMap<SVGInfo, QList<SLVMInfo>> getLVMInfos();
    QList<SDeviceInfo> getUSBDeviceInfos();
    QString getOldEfi() { return {}; }

    QString catalogDiskIdForPath(const QString &path) const;
    QString diskPathForCatalogId(const QString &id) const;
    QString catalogIdForPath(const QString &path) const;

signals:
    void deviceChanged(const QString &path);
    void usbDeviceChanged(const QString &path);

public slots:
    void quitUSBScan();

private:
    explicit DeviceManager(QObject *parent = nullptr);
    DeviceManager(const DeviceManager &) = delete;
    void operator=(const DeviceManager &) = delete;

    DeviceCatalog m_catalog;
    QMap<SDeviceInfo, QList<SPartitionInfo>> m_devicesInfos;
    QMap<SVGInfo, QList<SLVMInfo>> m_lvmInfos;
    QList<SDeviceInfo> m_usbDeviceInfos;
    QMap<QString, QString> m_idByPath;
    QMap<QString, QString> m_pathByCatalogId;
};

#endif // DEVICEMANAGER_H
