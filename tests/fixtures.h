#pragma once

#include "core/protocol.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using Object = QJsonObject;
using Array = QJsonArray;

inline Object ready(const QString &scan = "s1")
{
    auto device = [](QString id, QString fs, QString disk, bool whole = false) -> Object {
        return {{"id", id}, {"name", id}, {"disk", whole}, {"disks", Array{disk}}, {"fs", fs},
                {"path", "/dev/" + id}, {"bytes", "34359738368"}, {"free", "1234567890"},
                {"protected", disk == "sdc"}, {"encrypted", false}, {"stage1", false}, {"swap", false},
                {"model", "NVMe Test Disk"}, {"serial", QString(160, 'X')}};
    };
    Object settings{{"layouts", Array{"cn", "us"}}, {"locales", Array{"en_US.UTF-8", "zh_CN.UTF-8"}},
                    {"timezone", "Asia/Shanghai"}, {"zones", Array{"Asia/Shanghai", "Europe/Paris"}},
                    {"language", "en_US.UTF-8"}, {"ntp", true}, {"hostname", "live.local"}, {"interfaces", Array{"enp2s0"}}};
    Object capacity{{"esp", 600}, {"boot", 2560}, {"root", 12288}, {"data", 2048}, {"swapSuggestionLimit", 8192}};
    Object catalog{{"settings", settings}, {"capacity", capacity}, {"usable", Array{"sda", "sdb"}},
                   {"systems", Array{}}, {"efi", true}, {"iscsi", true}, {"source", Object{{"required", "8456789000"}}},
                   {"devices", Array{device("sda", "disklabel", "sda", true), device("sda1", "ext4", "sda"),
                                     device("sda2", "luks", "sda"), device("sdb", "disklabel", "sdb", true),
                                     device("sdc", "disklabel", "sdc", true), device("sdc1", "luks", "sdc")}},
                   {"schemes", Array{"BTRFS", "PLAIN", "LVM"}}, {"types", Array{"PARTITION", "LVM", "LVM_THINP"}},
                   {"rootBootSchemes", Array{"BTRFS", "PLAIN"}}, {"encryptedBoot", false},
                   {"formats", Array{"efi", "ext4", "swap", "xfs"}}};
    return {{"state", "ready"}, {"catalog", catalog}, {"scan", scan}};
}

inline Object reviewFrame(const Object &state, const QString &method = "free", const QString &root = "sda1")
{
    const auto catalog = state["catalog"].toObject();
    auto devices = catalog["devices"].toArray();
    devices.append(Object{{"id", "esp"}, {"name", "esp"}, {"path", "/dev/esp"}, {"fs", "efi"},
                          {"disks", Array{"sda"}}, {"disk", false}, {"stage1", true}, {"encrypted", false},
                          {"protected", false}, {"swap", false}, {"bytes", "629145600"}});
    const Object attrs{{"bytes", "123"}, {"disks", "sda"}, {"format", "ext4"}};
    const Object model{{"selected", Array{"sda"}}, {"clear", method == "erase" ? Array{"sda"} : Array{}},
                       {"devices", devices}, {"boot", "sda"}, {"bootDevice", root},
                       {"mounts", Object{{"/", root}, {"/boot/efi", "esp"}}}, {"keepOrder", false}, {"efi", true},
                       {"available", "34359738368"}, {"actions", Array{Array{"destroy", "format", root, root, attrs}}}};
    const Object account{{"users", Array{Object{{"name", "fixture"}, {"admin", true}, {"locked", false}}}}, {"rootLocked", true},
                         {"interfaces", Array{}}, {"hostname", "host.local"}, {"language", "zh_CN.UTF-8"},
                         {"layouts", Array{"us"}}, {"console", "us"}, {"timezone", "Asia/Shanghai"},
                         {"utc", true}, {"ntp", false}, {"servers", Array{}}};
    const Object plan{{"model", model}, {"mode", method}, {"source", catalog["source"]},
                      {"preserved", Array{}}, {"settings", account}, {"warnings", Array{"review-warning"}}};
    return {{"state", "review"}, {"token", "plan-1"}, {"scan", state["scan"]}, {"review", plan}};
}

inline QByteArray frame(const Object &value)
{
    return QJsonDocument(value).toJson(QJsonDocument::Compact) + '\n';
}

inline Object message(const Request &request)
{
    return QJsonDocument::fromJson(ProtocolCodec::encode(request)).object();
}

inline Snapshot snapshot(const Object &data)
{
    auto result = ProtocolCodec::decode(frame(data));
    if (!result)
        qFatal("Invalid test fixture");
    return std::move(*result);
}
