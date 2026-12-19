#pragma once

#include <QList>
#include <QLocale>
#include <QMap>
#include <QStringList>
#include <optional>

inline QString trDde(const char *en, const char *zh)
{
    return QString::fromUtf8(QLocale().language() == QLocale::Chinese ? zh : en);
}

enum class Method { Free, Erase, Reclaim, Reinstall, Manual, Advanced };
inline constexpr Method methods[] = {Method::Free, Method::Erase, Method::Reclaim,
                                    Method::Reinstall, Method::Manual, Method::Advanced};
enum class Action { Mount, Create, Shrink, Delete };

QString methodKey(Method method);
QString methodLabel(Method method);
QString actionKey(Action action);
QList<Action> actionsFor(Method method);

struct Capacity {
    int root = 0, boot = 0, esp = 0, data = 0, swap = 0;
    int minimum(const QString &point) const;
};

struct Device {
    QString id, name, path, type, fs, label, model, serial, wwn, uuid;
    QStringList disks;
    bool disk = false, protectedDevice = true, encrypted = false, stage1 = false, swap = false;
    qint64 bytes = 0, free = -1;
    QString options, start, end, pttype;
    bool availableOn(const QStringList &selected) const;
};

struct ExistingSystem {
    QString name;
    QMap<QString, QString> mounts;
    QString scheme;
};

struct SettingsChoices {
    QStringList locales, layouts, zones, interfaces;
    QString timezone, language, hostname;
    bool ntp = false;
};

struct DeviceCatalog {
    QList<Device> devices;
    QList<ExistingSystem> systems;
    QStringList usable, schemes, formats, types, rootBootSchemes;
    QString suggested;
    Capacity capacity;
    SettingsChoices settings;
    bool efi = false, iscsi = false, encryptedBoot = false;
    qint64 required = 0;
    const Device *find(const QString &id) const;
    QStringList automaticFormats() const;
    QList<Device> unlockable() const;
};

struct StorageChange {
    Action action = Action::Mount;
    QString id, type, fs, point, options, raid;
    int mib = 0;
    bool format = false, encrypt = false;
};

// A draft is the sole source for preview. Widget visibility is a consequence
// of these choices and never determines a request.
class StorageDraft
{
public:
    void reset(DeviceCatalog catalog);
    const DeviceCatalog &catalog() const { return devices; }
    const QStringList &selected() const { return disks; }
    Method method() const { return mode; }
    const QList<StorageChange> &changes() const { return rows; }
    const ExistingSystem *reinstallTarget() const;
    QString effectiveScheme() const;
    bool automatic() const;
    bool usesEditor() const;
    bool canEncrypt() const;
    bool canChooseBootLocation() const;
    bool canChooseFormat() const;
    bool needsPassphrase() const;
    bool select(const QStringList &ids);
    bool setMethod(Method method);
    void setScheme(const QString &value);
    void setEncryption(bool value);
    void clearChanges();
    int replace(int index, StorageChange change);
    void remove(int index);
    void clearSecrets();
    QString error() const;
    QString boot, scheme, filesystem, passphrase, confirmation;
    bool keepOrder = false, rootBoot = false, hibernate = false, encrypt = false;

private:
    void discardUnusedKey();
    DeviceCatalog devices;
    QStringList disks;
    QList<StorageChange> rows;
    Method mode = Method::Free;
};

struct ProfileDraft {
    QString user, password, confirmation, root, rootConfirmation, hostname;
    QString language, keyboard, secondary, zone, clock = "auto", servers;
    bool admin = true, ntp = false;
    void refresh(const SettingsChoices &choices);
    QString error(const SettingsChoices &choices) const;
    void clearSecrets();

private:
    bool initialized = false;
};

// Transient editor state is copied into StorageDraft only on acceptance.
class VolumeDraft
{
public:
    VolumeDraft(const StorageDraft &storage, const StorageChange *original);
    const StorageChange &value() const { return row; }
    QList<Device> targets() const;
    QStringList formats() const;
    QStringList types() const;
    bool canEncrypt(const QString &type) const;
    bool partitionOnly() const;
    void setAction(Action value);
    void select(const QString &id);
    void setFormat(bool value);
    void setFilesystem(const QString &value);
    void setPoint(const QString &value);
    void setSize(int mib);
    int minimum() const;
    bool needsMount() const;
    bool valid() const;
    StorageChange result(const QString &type, const QString &raid, const QString &opts, bool cipher) const;

private:
    void suggest();
    const StorageDraft &storage;
    StorageChange row;
    bool automaticSize = true;
    QString previousFormat;
};

struct DeviceAction {
    QString action, type, id, name, format, point, disks;
    qint64 bytes = 0;
};

struct InstalledUser {
    QString name;
    bool admin = false;
};

struct InstallationPlan {
    Method method = Method::Free;
    QString boot, bootDevice;
    bool efi = false, keepOrder = false;
    qint64 available = 0, required = 0;
    QStringList selected, clear, preserved, warnings;
    QList<DeviceAction> actions;
    QList<Device> devices;
    QMap<QString, QString> mounts;
    QList<InstalledUser> users;
    QString language, console, timezone, hostname;
    bool rootLocked = true, utc = false, ntp = false;
    QStringList interfaces, layouts, servers;

    bool hasValidTargets() const;
    bool matches(const StorageDraft &storage, const ProfileDraft &account) const;
};
