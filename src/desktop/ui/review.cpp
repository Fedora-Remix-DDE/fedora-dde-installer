#include "pages.h"

namespace {
QString describePlan(const InstallationPlan &plan, const DeviceCatalog &catalog)
{
    QStringList lines;
    const auto section = [&](const QString &title) { lines << "" << "━━  " + title; };
    lines << (plan.efi ? "UEFI" : "BIOS") + QString("  ·  ") + methodLabel(plan.method)
             + trDde("  ·  Boot disk ", "  ·  引导盘 ") + plan.boot
             + trDde("  ·  Boot files ", "  ·  启动文件 ") + plan.bootDevice;
    if (plan.keepOrder)
        lines << trDde("Keep firmware boot order", "保留固件启动顺序");
    lines << trDde("Available / required   ", "可用空间 / 镜像需求   ") + amount(plan.available)
             + " / " + amount(plan.required);
    if (!plan.warnings.isEmpty()) {
        section(trDde("Warnings", "警告"));
        lines << plan.warnings;
    }

    QHash<QString, const Device *> after;
    for (const auto &device : plan.devices)
        after.insert(device.id, &device);
    section(trDde("Selected disks", "所选磁盘"));
    for (const auto &disk : catalog.devices) {
        if (disk.disk && plan.selected.contains(disk.name))
            lines << (plan.clear.contains(disk.name) ? trDde("ERASE  ", "清空  ") : "") + describe(disk);
    }
    section(trDde("Changes in execution order", "设备与文件系统变更"));
    for (const auto &a : plan.actions) {
        lines << a.action.toUpper() + " " + a.type + "  ·  " + a.id + "  ·  " + a.name + "  " + a.format
                 + "  " + amount(a.bytes) + "  " + a.point + "   [" + a.disks + "]";
        // A newly scheduled partition can reuse a deleted partition number.
        const auto *before = catalog.find(a.id);
        if (before && a.action != "create")
            lines << "    " + describe(*before);
        const auto *n = a.action == "destroy" ? before : after.value(a.id);
        if (n && !n->start.isEmpty())
            lines << trDde("    Sectors ", "    扇区 ") + n->start + " – " + n->end;
    }
    section(trDde("Final mount points", "最终挂载表"));
    for (auto [point, id] : plan.mounts.asKeyValueRange()) {
        const auto &device = *after.value(id);
        lines << point + "    " + describe(device) + (device.encrypted ? trDde(" · Encrypted", " · 已加密") : "");
        if (!device.options.isEmpty())
            lines << "    " + device.options;
    }
    for (const auto &n : plan.devices) {
        if (n.stage1)
            lines << trDde("Boot loader  ", "引导器  ") + describe(n);
        if (n.swap)
            lines << "swap    " + describe(n);
    }
    section(trDde("Retained devices", "保留的设备"));
    for (const auto &id : plan.preserved)
        lines << describe(*catalog.find(id));
    lines << trDde("Retaining a file system still allows changes to system files, user home ownership, "
                   "the kernel, GRUB, BLS, EFI/fedora and firmware boot entries. Back up important data.",
                   "保留文件系统仍可能修改系统文件、家目录属主、内核、GRUB、BLS、EFI/fedora 与固件启动项。请备份重要数据。");
    section(trDde("System settings", "系统设置"));
    for (const auto &user : plan.users)
        lines << user.name + (user.admin ? "  (wheel)" : "");
    lines << (plan.rootLocked ? trDde("root locked", "root 已锁定") : trDde("root enabled", "root 已启用"))
          << plan.hostname + "    " + plan.interfaces.join(", ")
          << plan.language + "    " + plan.layouts.join(", ") + "    TTY " + plan.console
          << plan.timezone + (plan.utc ? "   RTC UTC" : "   RTC local")
                 + (plan.ntp ? "   NTP " + plan.servers.join(" ") : "");
    return lines.join('\n');
}
}

ReviewPage::ReviewPage(WizardController &flow)
{
    auto *layout = new QVBoxLayout(this);
    approve->setObjectName("approve");
    layout->addWidget(summary);
    layout->addWidget(approve);
    connect(approve, &QCheckBox::toggled, &flow, &WizardController::approve);
}

void ReviewPage::render(const WizardController &flow, const DeviceCatalog &catalog)
{
    const QSignalBlocker block(approve);
    approve->setChecked(flow.approved());
    approve->setEnabled(flow.canApprove());
    if (const auto *plan = flow.plan()) {
        const auto description = describePlan(*plan, catalog);
        if (summary->toPlainText() != description)
            summary->setPlainText(description);
    } else if (!summary->document()->isEmpty()) {
        summary->clear();
    }
}
