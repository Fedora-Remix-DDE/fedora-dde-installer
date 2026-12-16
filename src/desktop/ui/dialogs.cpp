#include "storage.h"

namespace {
class StorageForm : public QDialog
{
public:
    StorageForm(QWidget *owner, const QString &title, int height) : QDialog(owner)
    {
        setWindowTitle(title);
        auto *layout = new QVBoxLayout(this);
        auto *area = new QScrollArea;
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        auto *fields = new QWidget;
        form = new QFormLayout(fields);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        area->setWidget(fields);
        layout->addWidget(area, 1);
        auto *buttons = new QDialogButtonBox;
        ok = buttons->addButton(trDde("OK", "确定"), QDialogButtonBox::AcceptRole);
        ok->setObjectName("ok");
        buttons->addButton(trDde("Cancel", "取消"), QDialogButtonBox::RejectRole);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        layout->addWidget(buttons);
        resize(fitToScreen(owner, {580, height}));
    }

    void accept() override
    {
        if (ok->isEnabled())
            QDialog::accept();
    }

    QFormLayout *form;
    QPushButton *ok;
};

class SizeInput final : public QSpinBox
{
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }
};

class VolumeDialog final : public StorageForm
{
public:
    VolumeDialog(QWidget *owner, const StorageDraft &storage, const StorageChange *original);
    StorageChange change() const
    {
        return editor.result(type->currentText(), raid->text(), opts->text(), cipher->isChecked());
    }

private:
    void updateTargets();
    void refreshFormat();
    void refreshMount();
    VolumeDraft editor;
    const Method method;
    const QList<Action> actions;
    Choice *op = new Choice("operation");
    Choice *target = new Choice("target");
    Choice *fs = new Choice("formatType");
    Choice *type = new Choice("volumeType");
    QLineEdit *point = new QLineEdit;
    QLineEdit *opts = new QLineEdit;
    QLineEdit *raid = new QLineEdit;
    QCheckBox *format = new CheckBox(trDde("Reformat and erase this device", "重新格式化该设备并清空其文件"));
    QCheckBox *cipher = new CheckBox(trDde("Encrypt new volume", "加密新卷"));
    SizeInput *mib = new SizeInput;
    QLabel *minimum = label("");
};
}

void DialogHost::open(QDialog *editor, std::function<void()> apply)
{
    if (current) {
        editor->deleteLater();
        return;
    }
    current = editor;
    editor->setAttribute(Qt::WA_DeleteOnClose);
    connect(editor, &QDialog::finished, this, [this, editor, apply](int result) {
        if (current == editor) {
            current.clear();
            if (result == QDialog::Accepted && editor->isEnabled())
                apply();
        }
        for (auto *edit : editor->findChildren<QLineEdit *>())
            if (edit->echoMode() == QLineEdit::Password)
                edit->clear();
    });
    editor->open();
}

void DialogHost::dismiss()
{
    if (current)
        current->reject();
}

void StoragePage::unlock()
{
    auto *editor = new StorageForm(this, trDde("Unlock LUKS", "解锁 LUKS"), 200);
    auto *target = new Choice("target");
    for (const auto &device : draft.catalog().unlockable())
        target->addDevice(describe(device), device.id);
    auto *pass = secret("unlockPassword");
    editor->form->addRow(trDde("Device", "设备"), target);
    editor->form->addRow(trDde("Passphrase", "口令"), pass);
    editor->ok->setEnabled(false);
    connect(pass, &QLineEdit::textChanged, editor, [=] {
        editor->ok->setEnabled(target->currentIndex() >= 0 && !pass->text().isEmpty());
    });
    connect(target, &QComboBox::currentIndexChanged, pass, &QLineEdit::clear);
    dialogs.open(editor, [this, target, pass] {
        controller.unlock({target->currentData().toString(), pass->text()});
    });
}

void StoragePage::attach()
{
    auto *editor = new StorageForm(this, "iSCSI", 300);
    auto *portal = new QLineEdit;
    auto *iqn = new QLineEdit;
    auto *initiator = new QLineEdit;
    auto *user = new QLineEdit;
    auto *pass = secret("iscsiPassword");
    portal->setObjectName("portal");
    iqn->setObjectName("iqn");
    editor->form->addRow("IP (3260)", portal);
    editor->form->addRow("Initiator IQN", initiator);
    editor->form->addRow("Target IQN", iqn);
    editor->form->addRow("CHAP", user);
    editor->form->addRow(trDde("Password", "密码"), pass);
    editor->ok->setEnabled(false);
    connect(portal, &QLineEdit::textChanged, editor, [=] {
        editor->ok->setEnabled(!portal->text().trimmed().isEmpty());
    });
    dialogs.open(editor, [this, portal, iqn, initiator, user, pass] {
        controller.attach({portal->text().trimmed(), iqn->text().trimmed(), initiator->text().trimmed(),
                           user->text(), pass->text()});
    });
}

void StoragePage::edit(int index)
{
    if (draft.selected().isEmpty() || index >= draft.changes().size())
        return;
    const auto *original = index < 0 ? nullptr : &draft.changes().at(index);
    auto *editor = new VolumeDialog(this, draft, original);
    dialogs.open(editor, [this, editor, index] {
        renderRows(draft.replace(index, editor->change()));
    });
}

VolumeDialog::VolumeDialog(QWidget *owner, const StorageDraft &storage, const StorageChange *original)
    : StorageForm(owner, trDde("Storage change", "编辑存储变更"), 420),
      editor(storage, original), method(storage.method()), actions(actionsFor(method))
{
    for (auto action : actions) {
        QString text;
        switch (action) {
        case Action::Mount: text = trDde("Assign mount point", "分配挂载点"); break;
        case Action::Create: text = trDde("New volume", "新建卷"); break;
        case Action::Shrink: text = trDde("Shrink to size", "缩小到指定容量"); break;
        case Action::Delete: text = trDde("Delete device", "删除设备"); break;
        }
        op->addItem(text, actionKey(action));
    }
    const auto &initial = editor.value();
    op->setCurrentIndex(actions.indexOf(initial.action));
    point->setObjectName("mountPoint");
    point->setPlaceholderText("/   /home   /boot   /boot/efi");
    point->setText(initial.point == "none" ? "" : initial.point);
    opts->setText(initial.options);
    raid->setText(initial.raid);
    format->setObjectName("format");
    cipher->setObjectName("volumeEncrypt");
    cipher->setChecked(initial.encrypt);
    mib->setObjectName("sizeMiB");
    mib->setRange(1, INT_MAX);
    mib->setSuffix(" MiB");
    options(type, storage.catalog().types, initial.type);
    form->addRow(trDde("Action", "操作"), op);
    form->addRow(trDde("Device", "设备"), target);
    form->addRow(trDde("Type", "卷类型"), type);
    form->addRow(trDde("Size", "容量"), mib);
    form->addRow(minimum);
    form->addRow(format);
    form->addRow(trDde("File system", "文件系统"), fs);
    form->addRow(trDde("Mount point", "挂载点"), point);
    form->addRow(trDde("Mount options", "挂载选项"), opts);
    form->addRow(trDde("RAID level", "RAID 级别"), raid);
    form->addRow(cipher);
    updateTargets();
    connect(op, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0)
            return;
        editor.setAction(actions.at(index));
        const QSignalBlocker block(point);
        point->clear();
        opts->clear();
        raid->clear();
        cipher->setChecked(false);
        type->setCurrentIndex(0);
        updateTargets();
    });
    connect(target, &QComboBox::currentIndexChanged, this, [this] {
        editor.select(target->currentData().toString());
        opts->clear();
        refreshFormat();
    });
    connect(format, &QCheckBox::toggled, this, [this](bool checked) {
        editor.setFormat(checked);
        refreshFormat();
    });
    connect(type, &QComboBox::currentIndexChanged, this, &VolumeDialog::refreshMount);
    connect(mib, &QSpinBox::valueChanged, this, [this](int value) {
        editor.setSize(value);
        refreshMount();
    });
    connect(fs, &QComboBox::currentTextChanged, this, [this](const QString &name) {
        editor.setFilesystem(name);
        refreshMount();
    });
    connect(point, &QLineEdit::textChanged, this, [this](const QString &path) {
        editor.setPoint(path);
        refreshMount();
    });
}

void VolumeDialog::updateTargets()
{
    const QSignalBlocker block(target);
    target->clear();
    for (const auto &device : editor.targets())
        target->addDevice(describe(device), device.id);
    target->setPlaceholderText(trDde("Select a device", "请选择设备"));
    target->setCurrentIndex(target->findData(editor.value().id));
    target->setToolTip(Qt::convertFromPlainText(target->currentText()));
    refreshFormat();
}

void VolumeDialog::refreshFormat()
{
    const QSignalBlocker fsSignals(fs), formatSignals(format);
    const auto &row = editor.value();
    const bool create = row.action == Action::Create;
    const bool mount = row.action == Action::Mount;
    form->setRowVisible(target, !create);
    form->setRowVisible(type, create);
    form->setRowVisible(cipher, create);
    form->setRowVisible(format, mount);
    form->setRowVisible(fs, mount || create);
    form->setRowVisible(mib, create || row.action == Action::Shrink);
    format->setChecked(mount && row.format);
    format->setEnabled(!row.id.isEmpty());
    fs->setEnabled(row.format);
    options(fs, editor.formats(), row.fs);
    refreshMount();
}

void VolumeDialog::refreshMount()
{
    const QSignalBlocker fsSignals(fs), sizeSignals(mib);
    const auto &row = editor.value();
    const bool create = row.action == Action::Create;
    if (create) {
        const QSignalBlocker typesBlocked(type);
        const auto choices = editor.types();
        if (type->count() != choices.size() || !choices.contains(type->currentText()))
            options(type, choices, type->currentText());
        type->setEnabled(choices.size() > 1);
        cipher->setEnabled(editor.canEncrypt(type->currentText()));
        if (!cipher->isEnabled())
            cipher->setChecked(false);
    }
    form->setRowVisible(raid, create && type->currentText() != "PARTITION");
    form->setRowVisible(point, editor.needsMount());
    form->setRowVisible(opts, method == Method::Manual && editor.needsMount());
    fs->setCurrentText(row.fs);
    fs->setToolTip(Qt::convertFromPlainText(row.fs));
    if (mib->value() != row.mib)
        mib->setValue(row.mib);
    const int limit = editor.minimum();
    if (row.mib < limit)
        minimum->setText(trDde("%1 requires at least %2 MiB.", "%1 至少需要 %2 MiB。").arg(row.point).arg(limit));
    const bool invalidShrink = row.action == Action::Shrink && !row.id.isEmpty() && !editor.valid();
    if (invalidShrink)
        minimum->setText(trDde("Choose a smaller size than the current device.", "缩小后的容量必须小于当前设备容量。"));
    form->setRowVisible(minimum, row.mib < limit || invalidShrink);
    ok->setEnabled(editor.valid() && (!create || type->currentIndex() >= 0));
}
