#include "protocol.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace {
using Object = QJsonObject;

Object change(const StorageChange &row, Method mode)
{
    Object data{{"op", actionKey(row.action)}};
    if (row.action == Action::Create) {
        data["type"] = row.type;
        data["raid"] = row.raid;
        data["encrypt"] = row.encrypt;
    } else {
        data["id"] = row.id;
    }
    if (row.action == Action::Shrink || row.action == Action::Create)
        data["mib"] = row.mib;
    if (row.action == Action::Mount || row.action == Action::Create) {
        data["point"] = row.point;
        data["fs"] = row.fs;
        data["format"] = row.action == Action::Create || row.format;
        if (mode == Method::Manual)
            data["options"] = row.options;
    }
    return data;
}

Object layout(const StorageDraft &draft)
{
    QJsonArray rows;
    for (const auto &row : draft.changes())
        rows.append(change(row, draft.method()));
    auto *target = draft.method() == Method::Reinstall ? draft.reinstallTarget() : nullptr;
    return {{"mode", methodKey(draft.method())}, {"disks", QJsonArray::fromStringList(draft.selected())},
            {"boot", draft.boot}, {"keepOrder", draft.keepOrder}, {"scheme", draft.effectiveScheme()},
            {"fs", draft.canChooseFormat() ? draft.filesystem : ""}, {"system", target ? target->mounts.value("/") : ""},
            {"rootBoot", draft.canChooseBootLocation() && draft.rootBoot}, {"encrypt", draft.canEncrypt() && draft.encrypt},
            {"hibernate", draft.automatic() && draft.hibernate},
            {"passphrase", draft.needsPassphrase() ? draft.passphrase : ""}, {"rows", rows}};
}

Object settings(const ProfileDraft &draft)
{
    QJsonArray users{Object{{"name", draft.user}, {"password", draft.password}, {"admin", draft.admin}}};
    QJsonArray layouts{draft.keyboard};
    if (!draft.secondary.isEmpty() && draft.secondary != draft.keyboard)
        layouts.append(draft.secondary);
    const QStringList servers = draft.ntp ? draft.servers.simplified().split(' ', Qt::SkipEmptyParts) : QStringList{};
    return {{"users", users}, {"root", draft.root}, {"hostname", draft.hostname},
            {"language", draft.language}, {"layouts", layouts}, {"timezone", draft.zone}, {"rtc", draft.clock},
            {"ntp", draft.ntp}, {"servers", QJsonArray::fromStringList(servers)}};
}

struct Encoder {
    Object operator()(Rescan) const { return {{"op", "rescan"}}; }
    Object operator()(Back) const { return {{"op", "back"}}; }
    Object operator()(Close) const { return {{"op", "close"}}; }
    Object operator()(const Unlock &u) const
    {
        return {{"op", "unlock"}, {"id", u.id}, {"password", u.password}};
    }
    Object operator()(const Attach &a) const
    {
        return {{"op", "iscsi"}, {"address", a.address}, {"target", a.target},
                {"initiator", a.initiator}, {"user", a.user}, {"password", a.password}};
    }
    Object operator()(const Preview &p) const
    {
        return {{"op", "preview"}, {"layout", layout(p.layout)}, {"settings", settings(p.profile)}};
    }
    Object operator()(const Commit &c) const
    {
        return {{"op", "commit"}, {"token", c.token}, {"approved", true}};
    }
    Object operator()(const Respond &r) const
    {
        return {{"op", "respond"}, {"token", r.token}, {"continue", r.answer}};
    }
};
}

QByteArray ProtocolCodec::encode(const Request &request)
{
    Object data = std::visit(Encoder{}, request.command);
    if (!request.scan.isEmpty())
        data["scan"] = request.scan;
    return QJsonDocument(data).toJson(QJsonDocument::Compact) + '\n';
}
