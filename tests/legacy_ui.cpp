#include "fixtures.h"
#include "bridge.h"
#include "CommonFunc.h"
#include "EncryptionSecret.h"
#include "DeviceManager.h"
#include "PartitionOperateManager.h"
#include "PartitionFullDiskManager.h"
#include "PartitionSeniorManager.h"
#include "CMainWindow.h"
#include "SelectLanguageWidget.h"
#include "globals.h"

#include <DApplication>
#include <QStackedWidget>
#include <QtTest>

DWIDGET_USE_NAMESPACE

namespace {
Object legacyReady(const QString &scan)
{
    auto device = [](const QString &id, const QString &path, const QString &fs, bool disk,
                     const QString &bytes, const QString &start = {}, const QString &end = {}) {
        Object value{{"id", id}, {"name", id}, {"path", path}, {"fs", fs}, {"disk", disk},
                     {"type", disk ? "disk" : "partition"},
                     {"disks", Array{"sda"}}, {"protected", false}, {"encrypted", false},
                     {"stage1", false}, {"swap", false}, {"bytes", bytes}, {"free", "0"},
                     {"model", "Test Disk"}, {"serial", "TEST"}, {"pttype", disk ? "gpt" : ""},
                     {"label", ""}, {"uuid", ""}, {"options", ""}};
        if (!start.isEmpty()) {
            value["start"] = start;
            value["end"] = end;
        }
        return value;
    };
    Object settings{{"layouts", Array{"us", "cn"}}, {"locales", Array{"en_US.UTF-8", "zh_CN.UTF-8"}},
                    {"timezone", "Etc/UTC"}, {"zones", Array{"Etc/UTC", "Asia/Shanghai"}},
                    {"language", "en_US.UTF-8"}, {"ntp", false}, {"hostname", "live.local"},
                    {"interfaces", Array{"enp2s0"}}};
    Object capacity{{"esp", 600}, {"boot", 2560}, {"root", 12288}, {"data", 2048},
                    {"swapSuggestionLimit", 8192}};
    Object catalog{{"settings", settings}, {"capacity", capacity}, {"usable", Array{"sda"}},
                   {"systems", Array{}}, {"efi", true}, {"iscsi", true},
                   {"source", Object{{"required", "8456789000"}}},
                   {"devices", Array{
                       device("sda", "/dev/sda", "disklabel", true, "34359738368"),
                       device("sda1", "/dev/sda1", "ext4", false, "1073741824", "2048", "2099199"),
                       device("sda2", "/dev/sda2", "ext4", false, "17179869184", "2099200", "35653631")}},
                   {"schemes", Array{"BTRFS", "PLAIN", "LVM"}},
                   {"types", Array{"PARTITION", "LVM"}},
                   {"rootBootSchemes", Array{"BTRFS", "PLAIN"}},
                   {"encryptedBoot", false},
                   {"formats", Array{"efi", "ext4", "swap", "xfs", "btrfs"}}};
    return {{"state", "ready"}, {"scan", scan}, {"catalog", catalog}};
}

Object object(const Request &request)
{
    return message(request);
}
}

class LegacyUiTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(QFileInfo::exists(QStringLiteral(FEDORA_DDE_SOURCE_CONFIG_DIR)
                                  + "/settings/default_settings.ini"));
        auto *bridge = InstallerBridge::instance();
        QObject::connect(&bridge->controller(), &WizardController::submit, this,
                         [this](const Request &request) { sent.append(object(request)); });
    }

    void windowAndBridgeFlow()
    {
        auto *bridge = InstallerBridge::instance();
        bridge->controller().receive(snapshot(legacyReady("scan-1")));
        QCOMPARE(DeviceManager::instance()->catalog().usable, QStringList{"sda"});
        QCOMPARE(CommonFunc::getSettingsString("DI_LOCALE"), QString("en_US"));
        QCOMPARE(CommonFunc::getSettingsString("DI_TIMEZONE"), QString("Etc/UTC"));
        QCOMPARE(CommonFunc::getSettingsString("DI_LAYOUT"), QString("us"));

        MainWindow window;
        QVERIFY(window.loadFrames());
        window.show();
        QCoreApplication::processEvents();
        QVERIFY(window.isVisible());
        auto *pages = window.findChild<QStackedWidget *>("pages");
        QVERIFY(pages);
        QCOMPARE(pages->currentIndex(), 0);
        QVERIFY(window.findChild<SelectLanguageWidget *>());
        window.hide();
    }

    void fullDiskPreviewUsesAnacondaErase()
    {
        auto *bridge = InstallerBridge::instance();
        bridge->controller().receive(snapshot(legacyReady("scan-2")));
        sent.clear();

        PartitionFullDiskManager::instance()->setPartitionMode(FullDiskMode);
        PartitionFullDiskManager::instance()->resetDisk();
        const auto devices = PartitionOperateManager::instance()->getCurrentDevice();
        QVERIFY(!devices.isEmpty());
        SDeviceInfo target = devices.first();
        target.isCrypt = false;
        QString error;
        QVERIFY2(PartitionFullDiskManager::instance()->addSystemDisk(target, error), qPrintable(error));
        QVERIFY2(PartitionSeniorManager::instance()->checkPartition(error), qPrintable(error));

        QVERIFY(bridge->applyAccount("fixture", "secret", "secret", "", "", "test-host", "", false));
        bridge->applyRegion("en_US", "us", "", "Etc/UTC", "en_US");
        bridge->requestPreview();
        QCOMPARE(sent.size(), 1);
        const auto request = sent.takeFirst();
        QCOMPARE(request["op"].toString(), QString("preview"));
        const auto layout = request["layout"].toObject();
        QCOMPARE(layout["mode"].toString(), QString("erase"));
        QCOMPARE(layout["disks"].toArray(), Array{"sda"});
        QCOMPARE(layout["boot"].toString(), QString("sda"));
        QCOMPARE(layout["scheme"].toString(), QString("PLAIN"));
        QCOMPARE(layout["fs"].toString(), QString("xfs"));
        QCOMPARE(layout["encrypt"].toBool(), false);
        QVERIFY(layout["rows"].toArray().isEmpty());
        const auto settings = request["settings"].toObject();
        QCOMPARE(settings["users"].toArray().first().toObject()["name"].toString(), QString("fixture"));
        QCOMPARE(settings["hostname"].toString(), QString("test-host"));
        QCOMPARE(settings["language"].toString(), QString("en_US.UTF-8"));
        QCOMPARE(settings["layouts"].toArray(), Array{"us"});
        QCOMPARE(settings["timezone"].toString(), QString("Etc/UTC"));
    }

    void fullDiskFilesystemSelectionDoesNotUseFedoraDefault()
    {
        auto *bridge = InstallerBridge::instance();
        bridge->controller().receive(snapshot(legacyReady("scan-2b")));
        sent.clear();
        CommonFunc::setFullDiskFilesystem("btrfs");
        PartitionFullDiskManager::instance()->setPartitionMode(FullDiskMode);
        PartitionFullDiskManager::instance()->resetDisk();
        const auto devices = PartitionOperateManager::instance()->getCurrentDevice();
        QVERIFY(!devices.isEmpty());
        SDeviceInfo target = devices.first();
        target.isCrypt = false;
        QString error;
        QVERIFY2(PartitionFullDiskManager::instance()->addSystemDisk(target, error), qPrintable(error));
        QVERIFY2(PartitionSeniorManager::instance()->checkPartition(error), qPrintable(error));
        bridge->requestPreview();
        QCOMPARE(sent.size(), 1);
        const auto layout = sent.takeFirst()["layout"].toObject();
        QCOMPARE(layout["mode"].toString(), QString("erase"));
        QCOMPARE(layout["scheme"].toString(), QString("BTRFS"));
        QCOMPARE(layout["fs"].toString(), QString(""));
        CommonFunc::setFullDiskFilesystem("xfs");
    }

    void advancedPreviewMapsDeleteCreateAndEncryption()
    {
        auto *bridge = InstallerBridge::instance();
        bridge->controller().receive(snapshot(legacyReady("scan-3")));
        sent.clear();

        PartitionOperateManager::instance()->setPartitionMode(AdvancedMode);
        PartitionFullDiskManager::instance()->setPartitionMode(AdvancedMode);
        PartitionFullDiskManager::instance()->resetDisk();
        const auto devices = PartitionOperateManager::instance()->getCurrentDevice();
        QVERIFY(!devices.isEmpty());
        SDeviceInfo target = devices.first();
        target.isCrypt = true;
        QString error;
        QVERIFY2(PartitionFullDiskManager::instance()->addSystemDisk(target, error), qPrintable(error));
        QByteArray passphrase = "testsecret";
        QVERIFY(EncryptionSecret::store(passphrase, error));
        QVERIFY2(PartitionSeniorManager::instance()->checkPartition(error), qPrintable(error));

        QVERIFY(bridge->applyAccount("fixture", "secret", "secret", "", "", "test-host", "", false));
        bridge->applyRegion("en_US", "us", "", "Etc/UTC", "en_US");
        bridge->requestPreview();
        QCOMPARE(sent.size(), 1);
        const auto request = sent.takeFirst();
        const auto layout = request["layout"].toObject();
        QCOMPARE(layout["mode"].toString(), QString("advanced"));
        QCOMPARE(layout["disks"].toArray(), Array{"sda"});
        QCOMPARE(layout["boot"].toString(), QString("sda"));
        QCOMPARE(layout["passphrase"].toString(), QString("testsecret"));
        QVERIFY(!layout["encrypt"].toBool());
        const auto rows = layout["rows"].toArray();
        QSet<QString> deletes, creates;
        bool encryptedRoot = false, sawEfi = false, sawBoot = false;
        for (const auto &entry : rows) {
            const auto row = entry.toObject();
            if (row["op"].toString() == "delete") {
                deletes.insert(row["id"].toString());
            } else if (row["op"].toString() == "new") {
                creates.insert(row["point"].toString());
                QCOMPARE(row["type"].toString(), QString("PARTITION"));
                if (row["point"].toString() == "/boot/efi") {
                    sawEfi = row["fs"].toString() == "efi" && row["mib"].toInt() == 600;
                } else if (row["point"].toString() == "/boot") {
                    sawBoot = row["fs"].toString() == "ext4" && row["mib"].toInt() == 2560;
                } else if (row["point"].toString() == "/") {
                    encryptedRoot = row["encrypt"].toBool() && row["fs"].toString() == "btrfs";
                }
            }
        }
        QCOMPARE(deletes, QSet<QString>({"sda1", "sda2"}));
        QVERIFY(creates.contains("/boot/efi"));
        QVERIFY(creates.contains("/boot"));
        QVERIFY(creates.contains("/"));
        QVERIFY(sawEfi);
        QVERIFY(sawBoot);
        QVERIFY(encryptedRoot);
        EncryptionSecret::clear();
    }

    void mountExistingPartitionKeepsContent()
    {
        auto *bridge = InstallerBridge::instance();
        bridge->controller().receive(snapshot(legacyReady("scan-4")));
        sent.clear();

        PartitionOperateManager::instance()->setPartitionMode(AdvancedMode);
        PartitionFullDiskManager::instance()->setPartitionMode(AdvancedMode);
        PartitionFullDiskManager::instance()->resetDisk();
        auto current = PartitionOperateManager::instance()->getCurrentDeviceInfo();
        auto it = current.begin();
        QVERIFY(it != current.end());
        SDeviceInfo dev = it.key();
        auto parts = it.value();
        QCOMPARE(parts.size(), 4); // free + two existing partitions + maybe trailing free
        // Mount existing sda1 as root (format) and existing sda2 as /home without format.
        bool rootSet = false, homeSet = false;
        for (auto &part : parts) {
            if (part.id == "sda1") {
                part.mountPoint = "/";
                part.isNeedFormat = true;
                part.isMountOnly = false;
                rootSet = true;
            } else if (part.id == "sda2") {
                part.mountPoint = "/home";
                part.isNeedFormat = false;
                part.isMountOnly = true;
                homeSet = true;
            }
        }
        QVERIFY(rootSet && homeSet);
        PartitionOperateManager::instance()->updateDeviceInfo(dev, parts);

        QVERIFY(bridge->applyAccount("fixture", "secret", "secret", "", "", "test-host", "", false));
        bridge->applyRegion("en_US", "us", "", "Etc/UTC", "en_US");
        bridge->requestPreview();
        QCOMPARE(sent.size(), 1);
        const auto request = sent.takeFirst();
        const auto layout = request["layout"].toObject();
        QCOMPARE(layout["mode"].toString(), QString("advanced"));
        bool sawRoot = false, sawHome = false;
        for (const auto &entry : layout["rows"].toArray()) {
            const auto row = entry.toObject();
            if (row["op"].toString() != "mount")
                continue;
            if (row["id"].toString() == "sda1") {
                sawRoot = row["point"].toString() == "/" && row["format"].toBool();
            } else if (row["id"].toString() == "sda2") {
                sawHome = row["point"].toString() == "/home" && !row["format"].toBool()
                        && row["fs"].toString() == "ext4";
            }
        }
        QVERIFY(sawRoot);
        QVERIFY(sawHome);
    }

private:
    QList<Object> sent;
};

int main(int argc, char **argv)
{
    DApplication app(argc, argv);
    app.setApplicationName("fedora-dde-installer-test");
    LegacyUiTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "legacy_ui.moc"
