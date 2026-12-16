#include "profile.h"

ProfilePage::ProfilePage(ProfileDraft &model) : draft(model)
{
    auto *account = new QGroupBox(trDde("Account", "登录账户"));
    auto *region = new QGroupBox(trDde("Language, network and time", "语言、网络与时间"));
    columns->addWidget(account, 1);
    columns->addWidget(region, 1);
    auto *left = new QFormLayout(account);
    auto *right = new QFormLayout(region);
    for (auto form : {left, right}) {
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        form->setRowWrapPolicy(QFormLayout::WrapLongRows);
        form->setVerticalSpacing(12);
    }
    user->setObjectName("username");
    host->setObjectName("hostname");
    admin->setObjectName("admin");
    ntp->setObjectName("ntp");
    servers->setObjectName("servers");
    admin->setChecked(true);
    left->addRow(trDde("Username", "用户名"), user);
    left->addRow(trDde("Password", "密码"), pass);
    left->addRow(trDde("Confirm", "确认密码"), confirm);
    left->addRow(admin);
    left->addRow(label(trDde("Leave the root password blank to keep root locked. "
                             "Select Administrator if root is locked.",
                             "留空将锁定 root 账户。此时请勾选管理员。")));
    left->addRow("root", root);
    left->addRow(trDde("Confirm root", "确认 root 密码"), rootConfirm);
    left->addRow(trDde("Host name", "主机名"), host);
    left->addRow(interfaces);
    left->addRow(label(trDde("Use the Live desktop to edit connections before reviewing.",
                             "可在预览前通过 Live 桌面的网络设置修改连接。")));
    right->addRow(trDde("Locale", "语言和区域"), language);
    right->addRow(trDde("Keyboard", "键盘布局"), keyboard);
    right->addRow(trDde("Alt + Shift", "备用布局 (Alt + Shift)"), secondary);
    right->addRow(trDde("Time zone", "时区"), zone);
    clock->addItem(trDde("Automatic", "自动判断"), "auto");
    clock->addItem("UTC", "utc");
    clock->addItem(trDde("Local time", "本地时间"), "local");
    right->addRow(trDde("Hardware clock", "硬件时钟"), clock);
    right->addRow(ntp);
    servers->setPlaceholderText(trDde("Optional, separated by spaces", "可选，用空格分隔"));
    right->addRow("NTP", servers);
    connect(ntp, &QCheckBox::toggled, servers, &QWidget::setEnabled);
    const auto bind = [this](QLineEdit *edit, QString ProfileDraft::*field) {
        connect(edit, &QLineEdit::textChanged, this, [this, field](const QString &text) { draft.*field = text; });
    };
    bind(user, &ProfileDraft::user);
    bind(pass, &ProfileDraft::password);
    bind(confirm, &ProfileDraft::confirmation);
    bind(root, &ProfileDraft::root);
    bind(rootConfirm, &ProfileDraft::rootConfirmation);
    bind(host, &ProfileDraft::hostname);
    bind(servers, &ProfileDraft::servers);
    const auto choose = [this](Choice *box, QString ProfileDraft::*field) {
        connect(box, &QComboBox::currentTextChanged, this, [this, field](const QString &text) { draft.*field = text; });
    };
    choose(language, &ProfileDraft::language);
    choose(keyboard, &ProfileDraft::keyboard);
    choose(secondary, &ProfileDraft::secondary);
    choose(zone, &ProfileDraft::zone);
    connect(clock, &QComboBox::currentIndexChanged, this, [this] { draft.clock = clock->currentData().toString(); });
    connect(admin, &QCheckBox::toggled, this, [this](bool checked) { draft.admin = checked; });
    connect(ntp, &QCheckBox::toggled, this, [this](bool checked) { draft.ntp = checked; });
}

void ProfilePage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    columns->setDirection(width() < fontMetrics().horizontalAdvance('M') * 55
                              ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
}

void ProfilePage::load(const SettingsChoices &settings)
{
    const auto fill = [](Choice *box, const QStringList &values, const QString &selected) {
        const QSignalBlocker block(box);
        options(box, values);
        box->setCurrentIndex(values.indexOf(selected));
        box->setToolTip(Qt::convertFromPlainText(selected));
    };
    fill(language, settings.locales, draft.language);
    fill(keyboard, settings.layouts, draft.keyboard);
    fill(secondary, QStringList{""} + settings.layouts, draft.secondary);
    fill(zone, settings.zones, draft.zone);
    user->setText(draft.user);
    pass->setText(draft.password);
    confirm->setText(draft.confirmation);
    root->setText(draft.root);
    rootConfirm->setText(draft.rootConfirmation);
    admin->setChecked(draft.admin);
    host->setText(draft.hostname);
    servers->setText(draft.servers);
    clock->setCurrentIndex(clock->findData(draft.clock));
    ntp->setChecked(draft.ntp);
    servers->setEnabled(draft.ntp);
    interfaces->setText(settings.interfaces.isEmpty() ? trDde("Offline", "当前离线") : settings.interfaces.join(" · "));
}

void ProfilePage::clearSecrets()
{
    for (auto edit : {pass, confirm, root, rootConfirm})
        edit->clear();
}
