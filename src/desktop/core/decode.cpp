#include "protocol.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

namespace {
using Object = QJsonObject;

// Keep parsing atomic. A missing flag must never silently become false, and
// errors must not log a frame that could contain private information.
struct InvalidFrame {};

void require(bool ok)
{
    if (!ok)
        throw InvalidFrame{};
}

Object object(const QJsonValue &value)
{
    require(value.isObject());
    return value.toObject();
}

QJsonArray array(const QJsonValue &value)
{
    require(value.isArray());
    return value.toArray();
}

QString string(const QJsonValue &value)
{
    require(value.isString());
    return value.toString();
}

QString optionalString(const QJsonValue &value)
{
    return value.isUndefined() || value.isNull() ? QString{} : string(value);
}

QString identifier(const QJsonValue &value)
{
    auto text = string(value);
    require(!text.trimmed().isEmpty());
    return text;
}

bool flag(const QJsonValue &value)
{
    require(value.isBool());
    return value.toBool();
}

int integer(const QJsonValue &value, int minimum = 0)
{
    const int i = value.toInt(-1);
    require(i >= minimum);
    return i;
}

qint64 bytes(const QJsonValue &value)
{
    bool ok = false;
    const qint64 count = string(value).toLongLong(&ok);
    require(ok && count >= 0);
    return count;
}

QStringList strings(const QJsonValue &value)
{
    QStringList result;
    for (auto item : array(value))
        result << string(item);
    return result;
}

QMap<QString, QString> mounts(const QJsonValue &value)
{
    QMap<QString, QString> result;
    const auto points = object(value);
    for (auto it = points.begin(); it != points.end(); ++it)
        result.insert(it.key(), identifier(it.value()));
    return result;
}

QList<Device> devices(const QJsonValue &value)
{
    QList<Device> result;
    QSet<QString> ids;
    for (auto entry : array(value)) {
        const auto node = object(entry);
        Device d;
        d.id = identifier(node["id"]);
        require(!ids.contains(d.id));
        ids.insert(d.id);
        d.name = identifier(node["name"]);
        d.path = string(node["path"]);
        d.type = optionalString(node["type"]);
        d.fs = string(node["fs"]);
        d.disks = strings(node["disks"]);
        d.disk = flag(node["disk"]);
        d.protectedDevice = flag(node["protected"]);
        d.encrypted = flag(node["encrypted"]);
        d.stage1 = flag(node["stage1"]);
        d.swap = flag(node["swap"]);
        d.bytes = bytes(node["bytes"]);
        if (node.contains("free"))
            d.free = bytes(node["free"]);
        d.start = optionalString(node["start"]);
        d.end = optionalString(node["end"]);
        d.pttype = optionalString(node["pttype"]);
        d.label = optionalString(node["label"]);
        d.model = optionalString(node["model"]);
        d.serial = optionalString(node["serial"]);
        d.uuid = optionalString(node["uuid"]);
        d.wwn = optionalString(node["wwn"]);
        d.options = optionalString(node["options"]);
        result.append(d);
    }
    return result;
}

DeviceCatalog catalog(const Object &data)
{
    DeviceCatalog result;
    result.efi = flag(data["efi"]);
    result.iscsi = flag(data["iscsi"]);
    result.required = bytes(object(data["source"])["required"]);
    result.devices = devices(data["devices"]);
    result.usable = strings(data["usable"]);
    result.suggested = optionalString(data["suggested"]);
    require(result.suggested.isEmpty() ||
            (result.usable.size() == 1 && result.usable.first() == result.suggested));
    result.schemes = strings(data["schemes"]);
    result.rootBootSchemes = strings(data["rootBootSchemes"]);
    result.encryptedBoot = flag(data["encryptedBoot"]);
    result.formats = strings(data["formats"]);
    result.types = strings(data["types"]);
    require(result.required > 0 && !result.schemes.isEmpty());
    for (const auto &id : std::as_const(result.usable)) {
        const auto *drive = result.find(id);
        require(drive && drive->disk && !drive->protectedDevice);
    }
    for (auto entry : array(data["systems"])) {
        const auto system = object(entry);
        result.systems.append({string(system["name"]), mounts(system["mounts"]), string(system["scheme"])});
    }
    const auto size = object(data["capacity"]);
    result.capacity = {integer(size["root"], 1), integer(size["boot"], 1), integer(size["esp"], 1),
                       integer(size["data"], 1), integer(size["swapSuggestionLimit"], 1)};
    const auto settings = object(data["settings"]);
    result.settings = {strings(settings["locales"]), strings(settings["layouts"]), strings(settings["zones"]),
                       strings(settings["interfaces"]), string(settings["timezone"]), string(settings["language"]),
                       string(settings["hostname"]), flag(settings["ntp"])};
    return result;
}

Method method(const QString &key)
{
    for (auto m : methods)
        if (methodKey(m) == key)
            return m;
    throw InvalidFrame{};
}

InstallationPlan plan(const Object &data)
{
    InstallationPlan p;
    p.method = method(identifier(data["mode"]));
    p.warnings = strings(data["warnings"]);
    p.preserved = strings(data["preserved"]);
    p.required = bytes(object(data["source"])["required"]);
    const auto model = object(data["model"]);
    p.boot = identifier(model["boot"]);
    p.bootDevice = identifier(model["bootDevice"]);
    p.keepOrder = flag(model["keepOrder"]);
    p.efi = flag(model["efi"]);
    p.available = bytes(model["available"]);
    p.selected = strings(model["selected"]);
    p.clear = strings(model["clear"]);
    p.devices = devices(model["devices"]);
    p.mounts = mounts(model["mounts"]);
    require(p.hasValidTargets());
    for (auto entry : array(model["actions"])) {
        const auto row = array(entry);
        require(row.size() == 5);
        const auto attrs = object(row.at(4));
        p.actions.append({identifier(row.at(0)), identifier(row.at(1)), identifier(row.at(2)),
                          string(row.at(3)), string(attrs["format"]), optionalString(attrs["mount-point"]),
                          string(attrs["disks"]), bytes(attrs["bytes"])});
    }
    const auto settings = object(data["settings"]);
    for (auto entry : array(settings["users"])) {
        const auto user = object(entry);
        require(!flag(user["locked"]));
        p.users.append({identifier(user["name"]), flag(user["admin"])});
    }
    require(!p.users.isEmpty());
    p.rootLocked = flag(settings["rootLocked"]);
    p.hostname = string(settings["hostname"]);
    p.interfaces = strings(settings["interfaces"]);
    p.language = identifier(settings["language"]);
    p.layouts = strings(settings["layouts"]);
    p.console = identifier(settings["console"]);
    p.timezone = identifier(settings["timezone"]);
    p.utc = flag(settings["utc"]);
    p.ntp = flag(settings["ntp"]);
    p.servers = strings(settings["servers"]);
    return p;
}

Snapshot parse(const Object &data)
{
    Snapshot result;
    const QString state = identifier(data["state"]);
    result.error = optionalString(data["error"]);
    result.scan = optionalString(data["scan"]);
    result.task = optionalString(data["task"]);
    if (state == "running" || state == "succeeded")
        require(!result.task.trimmed().isEmpty());
    auto &progress = result.progress;
    progress.problem = optionalString(data["problem"]);
    progress.message = optionalString(data["message"]);
    if (state == "ready") {
        result.state = SessionState::Ready;
        require(!result.scan.isEmpty());
        result.catalog = catalog(object(data["catalog"]));
    } else if (state == "review") {
        result.state = SessionState::Reviewing;
        require(!result.scan.isEmpty());
        result.token = identifier(data["token"]);
        result.plan = plan(object(data["review"]));
    } else if (state == "new") {
        result.state = SessionState::ScanFailed;
    } else if (state == "running") {
        result.state = SessionState::Installing;
        if (data.contains("step"))
            progress.step = integer(data["step"]);
        if (data.contains("steps"))
            progress.steps = integer(data["steps"]);
        if (data.contains("question") && !data["question"].isNull()) {
            const auto question = object(data["question"]);
            progress.questionId = identifier(question["token"]);
            progress.question = identifier(question["message"]);
        }
    } else if (state == "succeeded") {
        require(progress.problem.isEmpty() && result.error.isEmpty());
        result.state = SessionState::Succeeded;
    } else if (state == "failed") {
        result.state = SessionState::Failed;
    } else {
        throw InvalidFrame{};
    }
    return result;
}
}

std::optional<Snapshot> ProtocolCodec::decode(const QByteArray &frame)
{
    if (frame.isEmpty() || frame.size() > snapshotLimit)
        return {};
    const auto document = QJsonDocument::fromJson(frame);
    if (!document.isObject())
        return {};
    try {
        return parse(document.object());
    } catch (const InvalidFrame &) {
        return {};
    }
}
