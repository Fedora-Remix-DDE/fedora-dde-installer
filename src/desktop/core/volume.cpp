#include "model.h"

VolumeDraft::VolumeDraft(const StorageDraft &draft, const StorageChange *original)
    : storage(draft)
{
    if (original) {
        row = *original;
        automaticSize = false;
    } else {
        setAction(actionsFor(storage.method()).value(0));
    }
}

QList<Device> VolumeDraft::targets() const
{
    QList<Device> result;
    for (const auto &node : storage.catalog().devices) {
        if (node.disk && (row.action == Action::Delete || row.action == Action::Shrink))
            continue;
        if (node.availableOn(storage.selected()))
            result << node;
    }
    return result;
}

QStringList VolumeDraft::formats() const
{
    if (row.format)
        return storage.catalog().formats;
    auto *device = storage.catalog().find(row.id);
    return device ? QStringList{device->fs} : QStringList{};
}

bool VolumeDraft::partitionOnly() const
{
    return (needsMount() && row.point.startsWith("/boot")) || row.fs == "biosboot" || row.fs == "prepboot";
}

QStringList VolumeDraft::types() const
{
    auto available = storage.catalog().types;
    if (partitionOnly())
        return available.contains("PARTITION") ? QStringList{"PARTITION"} : QStringList{};
    if (row.fs == "swap")
        available.removeAll("LVM_THINP");
    return available;
}

bool VolumeDraft::canEncrypt(const QString &type) const
{
    return row.action == Action::Create && !partitionOnly() && type != "LVM_THINP";
}

void VolumeDraft::setAction(Action value)
{
    row = {};
    row.action = value;
    automaticSize = true;
    row.type = storage.catalog().types.value(0);
    row.mib = storage.catalog().capacity.root;
    setFormat(value == Action::Create);
}

void VolumeDraft::select(const QString &id)
{
    row.id = id;
    row.options.clear();
    setFormat(false);
}

void VolumeDraft::setFormat(bool value)
{
    row.format = row.action == Action::Create || (row.action == Action::Mount && value);
    const auto choices = formats();
    const auto *device = storage.catalog().find(row.id);
    setFilesystem(device && choices.contains(device->fs) ? device->fs
                  : choices.contains("ext4") ? QString("ext4") : choices.value(0));
}

void VolumeDraft::setFilesystem(const QString &value)
{
    previousFormat.clear();
    row.fs = value;
    suggest();
}

void VolumeDraft::setPoint(const QString &value)
{
    row.point = value.trimmed();
    if (row.action == Action::Create && row.point == "/boot/efi" && formats().contains("efi")) {
        if (row.fs != "efi")
            previousFormat = row.fs;
        row.fs = "efi";
    } else if (!previousFormat.isEmpty()) {
        row.fs = previousFormat;
        previousFormat.clear();
    }
    suggest();
}

void VolumeDraft::setSize(int mib)
{
    automaticSize = false;
    row.mib = mib;
}

int VolumeDraft::minimum() const
{
    return row.action == Action::Create && needsMount() ? storage.catalog().capacity.minimum(row.point) : 0;
}

void VolumeDraft::suggest()
{
    if (!automaticSize || row.action != Action::Create)
        return;
    const auto &limits = storage.catalog().capacity;
    if (row.fs == "swap")
        row.mib = limits.swap;
    else if (minimum())
        row.mib = minimum();
    else
        row.mib = row.point.startsWith('/') ? limits.data : limits.root;
}

bool VolumeDraft::needsMount() const
{
    return (row.action == Action::Create || row.action == Action::Mount)
           && row.fs != "swap" && row.fs != "biosboot" && row.fs != "prepboot";
}

bool VolumeDraft::valid() const
{
    if (!actionsFor(storage.method()).contains(row.action))
        return false;
    if (row.action == Action::Create) {
        if (types().isEmpty() || row.mib <= 0 || row.mib < minimum())
            return false;
    } else {
        const auto *node = storage.catalog().find(row.id);
        if (!node || !node->availableOn(storage.selected()))
            return false;
        if (row.action == Action::Delete || row.action == Action::Shrink)
            return !node->disk && (row.action == Action::Delete
                                   || (row.mib > 0 && qint64(row.mib) * 1024 * 1024 < node->bytes));
    }
    return !row.fs.isEmpty() && formats().contains(row.fs) && (!needsMount() || row.point.startsWith('/'));
}

StorageChange VolumeDraft::result(const QString &type, const QString &raid, const QString &opts, bool cipher) const
{
    StorageChange change;
    change.action = row.action;
    if (row.action == Action::Create) {
        change.type = type;
        change.encrypt = canEncrypt(type) && cipher;
        if (type != "PARTITION")
            change.raid = raid.trimmed();
    } else {
        change.id = row.id;
    }
    if (row.action == Action::Create || row.action == Action::Shrink)
        change.mib = row.mib;
    if (row.action == Action::Create || row.action == Action::Mount) {
        change.fs = row.fs;
        change.format = row.format;
        change.point = needsMount() ? row.point : QString("none");
        if (storage.method() == Method::Manual && needsMount())
            change.options = opts.trimmed();
    }
    return change;
}
