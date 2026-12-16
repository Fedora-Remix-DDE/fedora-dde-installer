#include "storage.h"

namespace {
// Chameleon puts the check indicator on the trailing edge of the item.
// Keep that edge in the viewport even for long model names and serials.
class DiskDelegate final : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        return {1, qMax(32, QStyledItemDelegate::sizeHint(option, index).height() + 8)};
    }

    bool editorEvent(QEvent *event, QAbstractItemModel *model, const QStyleOptionViewItem &option,
                     const QModelIndex &index) override
    {
        // The view handles whole-row clicks. Retain Qt's keyboard handling
        // without toggling twice when the pointer hits the indicator itself.
        return !event->isPointerEvent() && QStyledItemDelegate::editorEvent(event, model, option, index);
    }
};
}

StoragePage::StoragePage(WizardController &flow, DialogHost &host)
    : controller(flow), draft(flow.storage()), dialogs(host)
{
    auto *layout = new QVBoxLayout(this);
    auto *tools = new QHBoxLayout;
    auto *refresh = new QPushButton(trDde("Rescan", "重新扫描"));
    refresh->setObjectName("rescan");
    unlockButton->setObjectName("unlock");
    iscsi->setObjectName("iscsi");
    hibernate->setObjectName("hibernate");
    keepOrder->setObjectName("keepOrder");
    capacity->setObjectName("capacity");
    header->addWidget(capacity, 1);
    tools->addWidget(refresh);
    tools->addWidget(unlockButton);
    tools->addWidget(iscsi);
    header->addLayout(tools);
    layout->addLayout(header);
    disks->setObjectName("disks");
    disks->setAccessibleName(trDde("Installation disks", "安装盘"));
    disks->setSelectionMode(QAbstractItemView::NoSelection);
    disks->setItemDelegate(new DiskDelegate(disks));
    disks->setTextElideMode(Qt::ElideRight);
    disks->setMinimumHeight(96);
    connect(disks, &QListWidget::itemClicked, this, [](QListWidgetItem *item) {
        if (item->flags().testFlag(Qt::ItemIsEnabled))
            item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    disks->setMaximumHeight(150);
    layout->addWidget(disks);
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->addRow(trDde("Boot disk", "引导盘"), boot);
    for (auto method : methods)
        mode->addItem(methodLabel(method), methodKey(method));
    form->addRow(trDde("Installation method", "安装方式"), mode);
    layout->addLayout(form);
    layout->addWidget(keepOrder);
    auto *autoForm = new QFormLayout(automatic);
    autoForm->setRowWrapPolicy(QFormLayout::WrapLongRows);
    autoForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    autoForm->addRow(trDde("Scheme", "存储方案"), scheme);
    autoForm->addRow(trDde("Default file system", "默认文件系统"), filesystem);
    connect(scheme, &QComboBox::currentTextChanged, this, [this](const QString &name) {
        draft.setScheme(name);
        renderSettings();
    });
    autoForm->addRow(systems);
    autoForm->addRow(rootBoot);
    autoForm->addRow(hibernate);
    autoForm->addRow(encrypt);
    rootBoot->setObjectName("rootBoot");
    encrypt->setObjectName("encrypt");
    layout->addWidget(automatic);
    auto *edits = new QVBoxLayout(editor);
    changes->setObjectName("changes");
    changes->setAccessibleName(trDde("Storage changes", "存储变更"));
    changes->setMinimumHeight(94);
    edits->addWidget(changes);
    auto *buttons = new QHBoxLayout;
    modify->setObjectName("modify");
    remove->setObjectName("remove");
    add->setObjectName("add");
    buttons->addWidget(add);
    buttons->addWidget(modify);
    buttons->addWidget(remove);
    buttons->addStretch();
    edits->addLayout(buttons);
    layout->addWidget(editor);
    auto *keys = new QFormLayout(password);
    keys->addRow(trDde("Disk passphrase", "磁盘口令"), key);
    keys->addRow(trDde("Confirm", "确认口令"), confirm);
    layout->addWidget(password);
    layout->addStretch();

    connect(refresh, &QPushButton::clicked, &controller, &WizardController::rescan);
    connect(unlockButton, &QPushButton::clicked, this, &StoragePage::unlock);
    connect(iscsi, &QPushButton::clicked, this, &StoragePage::attach);
    connect(disks, &QListWidget::itemChanged, this, &StoragePage::updateSelection);
    connect(mode, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0)
            return;
        if (draft.setMethod(methods[index]))
            controller.report(trDde("The installation method changed. Previous changes were cleared.",
                                    "安装方式已改变，原存储变更已清除。"));
        renderRows();
    });
    connect(boot, &QComboBox::currentIndexChanged, this, [this] { draft.boot = boot->currentData().toString(); });
    connect(filesystem, &QComboBox::currentIndexChanged, this, [this](int index) {
        draft.filesystem = index > 0 ? filesystem->currentText() : QString();
    });
    connect(keepOrder, &QCheckBox::toggled, this, [this](bool checked) { draft.keepOrder = checked; });
    connect(rootBoot, &QCheckBox::toggled, this, [this](bool checked) { draft.rootBoot = checked; });
    connect(hibernate, &QCheckBox::toggled, this, [this](bool checked) { draft.hibernate = checked; });
    connect(encrypt, &QCheckBox::toggled, this, [this](bool checked) {
        draft.setEncryption(checked);
        renderSettings();
    });
    connect(key, &QLineEdit::textChanged, this, [this](const QString &value) { draft.passphrase = value; });
    connect(confirm, &QLineEdit::textChanged, this, [this](const QString &value) { draft.confirmation = value; });
    connect(changes, &QListWidget::currentRowChanged, this, &StoragePage::updateActions);
    connect(add, &QPushButton::clicked, this, [this] { edit(-1); });
    connect(modify, &QPushButton::clicked, this, [this] {
        if (changes->currentRow() >= 0)
            edit(changes->currentRow());
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        if (changes->currentRow() >= 0) {
            const auto index = changes->currentRow();
            draft.remove(index);
            renderRows(index);
        }
    });
}

void StoragePage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    header->setDirection(width() < fontMetrics().horizontalAdvance('M') * 52
                             ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

void StoragePage::load()
{
    const auto &info = draft.catalog();
    const QSignalBlocker diskSignals(disks), methodSignals(mode), schemeSignals(scheme), fsSignals(filesystem);
    disks->clear();
    key->setText(draft.passphrase);
    confirm->setText(draft.confirmation);
    const auto &size = info.capacity;
    auto limits = trDde("%1   ·   / ≥ %2 MiB   ·   Image %3   ·   Separate /boot ≥ %4 MiB",
                        "%1   ·   根至少 %2 MiB   ·   镜像需要 %3   ·   独立 /boot 至少 %4 MiB")
                      .arg(info.efi ? "UEFI" : "BIOS").arg(size.root).arg(amount(info.required)).arg(size.boot);
    if (info.efi)
        limits += trDde("   ·   ESP ≥ %1 MiB", "   ·   ESP 至少 %1 MiB").arg(size.esp);
    capacity->setText(limits);
    options(filesystem, QStringList{trDde("Automatic", "自动选择")} + info.automaticFormats());
    options(scheme, info.schemes, draft.scheme);
    mode->setCurrentIndex(mode->findData(methodKey(draft.method())));
    iscsi->setVisible(info.iscsi);
    unlockButton->setEnabled(!info.unlockable().isEmpty());
    for (const auto &d : info.devices) {
        if (!d.disk)
            continue;
        auto *item = new QListWidgetItem(disks);
        item->setData(Qt::UserRole, d.id);
        const auto prefix = d.path + "  ·  " + amount(d.bytes) + "  ·  ";
        if (info.usable.contains(d.id) && !d.protectedDevice) {
            item->setCheckState(draft.selected().contains(d.id) ? Qt::Checked : Qt::Unchecked);
            item->setText(prefix + trDde("Free ", "空闲 ") + amount(d.free) + "  ·  " + d.model + "  " + d.serial);
        } else {
            item->setText(prefix + trDde("Protected or unavailable", "受保护或不可用"));
            item->setFlags(Qt::NoItemFlags);
        }
        item->setToolTip(Qt::convertFromPlainText(describe(d)));
    }
    updateSelection();
}

void StoragePage::updateSelection()
{
    QStringList selected;
    for (int i = 0; i < disks->count(); ++i) {
        const auto *item = disks->item(i);
        if (item->checkState() == Qt::Checked)
            selected << item->data(Qt::UserRole).toString();
    }
    if (draft.select(selected))
        controller.report(trDde("The disk selection changed. Recheck your storage changes.",
                                "所选磁盘已改变，请重新添加存储变更。"));

    const QSignalBlocker block(boot);
    boot->clear();
    for (const auto &id : draft.selected())
        if (const auto *device = draft.catalog().find(id))
            boot->addDevice(describe(*device), id);
    boot->setCurrentIndex(boot->findData(draft.boot));
    boot->setToolTip(Qt::convertFromPlainText(boot->currentText()));
    systems->clear();
    if (auto *system = draft.reinstallTarget()) {
        auto root = system->mounts.value("/");
        systems->addDevice(system->name + "  / " + root + "  /home " + system->mounts.value("/home"), root);
        // A combo with placeholder text keeps index -1 even after the first
        // insertion. Display the exact, unique target accepted by the draft.
        systems->setCurrentIndex(0);
    }
    systems->setPlaceholderText(trDde("Assign mount points manually", "请手动分配挂载点"));
    renderRows();
}

void StoragePage::renderSettings()
{
    const QSignalBlocker encryptionSignals(encrypt), fsSignals(filesystem), schemeSignals(scheme);
    scheme->setCurrentIndex(scheme->findText(draft.effectiveScheme()));
    scheme->setEnabled(draft.method() != Method::Reinstall);
    automatic->setVisible(draft.automatic());
    editor->setVisible(draft.usesEditor());
    systems->setVisible(draft.method() == Method::Reinstall);
    encrypt->setVisible(draft.canEncrypt());
    rootBoot->setVisible(draft.automatic() && draft.method() != Method::Reinstall);
    rootBoot->setEnabled(draft.canChooseBootLocation());
    rootBoot->setToolTip(draft.canChooseBootLocation() ? QString{} :
        trDde("The boot loader requires a separate /boot for this layout.", "引导器要求此布局使用独立 /boot。"));
    encrypt->setChecked(draft.encrypt);
    rootBoot->setChecked(draft.rootBoot);
    hibernate->setChecked(draft.hibernate);
    keepOrder->setChecked(draft.keepOrder);
    filesystem->setEnabled(draft.canChooseFormat());
    filesystem->setCurrentIndex(qMax(0, filesystem->findText(draft.filesystem)));
    filesystem->setToolTip(Qt::convertFromPlainText(filesystem->currentText()));
    password->setVisible(draft.needsPassphrase());
    if (!draft.needsPassphrase())
        clearSecrets();
}

void StoragePage::renderRows(int selection)
{
    changes->clear();
    for (const auto &row : draft.changes()) {
        QString action;
        switch (row.action) {
        case Action::Mount: action = row.format ? trDde("Format", "格式化") : trDde("Reuse", "保留"); break;
        case Action::Delete: action = trDde("Delete", "删除"); break;
        case Action::Create: action = trDde("Create", "新建"); break;
        case Action::Shrink: action = trDde("Shrink", "缩小"); break;
        }
        if (row.encrypt)
            action += trDde(" (encrypted)", "（加密）");
        auto *device = draft.catalog().find(row.id);
        const auto target = device ? describe(*device) : row.type;
        changes->addItem(QString("%1   %2   %3   %4   %5").arg(
            action, row.point, target, row.fs, row.mib ? QString::number(row.mib) + " MiB" : ""));
    }
    if (selection >= 0 && selection < changes->count())
        changes->setCurrentRow(selection);
    updateActions();
    renderSettings();
}

void StoragePage::updateActions()
{
    add->setEnabled(!draft.selected().isEmpty());
    modify->setEnabled(changes->currentRow() >= 0);
    remove->setEnabled(changes->currentRow() >= 0);
}

void StoragePage::clearSecrets()
{
    key->clear();
    confirm->clear();
}
