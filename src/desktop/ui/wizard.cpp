#include "wizard.h"

Wizard::Wizard(WizardController &flow)
    : controller(flow), storage(new StoragePage(flow, dialogs)), profile(new ProfilePage(flow.profile())),
      review(new ReviewPage(flow)), progress(new ProgressPage(flow))
{
    auto *frame = new QVBoxLayout(this);
    frame->setContentsMargins(26, 18, 26, 22);
    frame->setSpacing(12);
    QFont title = heading->font();
    title.setPointSize(18);
    title.setBold(true);
    heading->setFont(title);
    frame->addWidget(heading);
    pages->setObjectName("pages");
    frame->addWidget(pages, 1);
    auto scrollable = [](QWidget *form) {
        auto *area = new QScrollArea;
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        area->setWidget(form);
        return area;
    };
    addPage(WizardPage::Storage, scrollable(storage));
    addPage(WizardPage::Profile, scrollable(profile));
    addPage(WizardPage::Review, review);
    addPage(WizardPage::Progress, progress);
    auto *buttons = new QHBoxLayout;
    auto *brand = new QWidget;
    auto *row = new QHBoxLayout(brand);
    row->setContentsMargins(0, 0, 0, 0);
    auto *icon = new QLabel;
    icon->setPixmap(QIcon::fromTheme("fedora-dde-installer").pixmap(30));
    row->addWidget(icon);
    row->addWidget(label("Fedora Remix DDE  45"), 1);
    notice->setFrameShape(QFrame::NoFrame);
    notice->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    feedback->addWidget(brand);
    feedback->addWidget(notice);
    feedback->setFixedHeight(qMax(48, 3 * notice->fontMetrics().lineSpacing() + 10));
    feedback->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    buttons->addWidget(feedback, 1);
    for (auto button : {back, next}) {
        button->setMinimumSize(128, 38);
        buttons->addWidget(button);
    }
    back->setObjectName("back");
    next->setObjectName("next");
    frame->addLayout(buttons);
    connect(back, &QPushButton::clicked, this, [this] {
        if (!dialogs.active())
            controller.back();
    });
    connect(next, &QPushButton::clicked, this, [this] {
        if (!dialogs.active())
            controller.advance();
    });
    connect(&controller, &WizardController::changed, this, &Wizard::render);
    render();
}

void Wizard::addPage(WizardPage page, QWidget *widget)
{
    views.insert(page, widget);
    pages->addWidget(widget);
}

void Wizard::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const bool compact = width() < 560;
    layout()->setContentsMargins(compact ? 12 : 26, compact ? 8 : 18,
                                 compact ? 12 : 26, compact ? 8 : 22);
    for (auto *button : {back, next})
        button->setMinimumWidth(compact ? 88 : 128);
}

void Wizard::render()
{
    using State = SessionState;
    using Page = WizardPage;
    const auto page = controller.page();
    const auto state = controller.state();
    if (controller.scanId() != loadedScan || !controller.hasDraft())
        dialogs.dismiss();
    if (controller.scanId() != loadedScan) {
        loadedScan = controller.scanId();
        if (!loadedScan.isEmpty()) {
            storage->load();
            profile->load(controller.storage().catalog().settings);
        }
    }
    if (!controller.hasDraft()) {
        storage->clearSecrets();
        profile->clearSecrets();
    }
    review->render(controller, controller.storage().catalog());
    pages->setCurrentWidget(views.value(page));
    switch (page) {
    case Page::Storage:
        heading->setText(trDde("1   Storage", "1   选择安装位置"));
        next->setText(trDde("Continue", "下一步"));
        break;
    case Page::Profile:
        heading->setText(trDde("2   System", "2   设置系统"));
        next->setText(trDde("Review", "预览变更"));
        break;
    case Page::Review:
        heading->setText(trDde("3   Review installation", "3   核对变更"));
        next->setText(trDde("Install", "开始安装"));
        break;
    case Page::Progress:
        heading->setText(progress->render(state, controller.progress()));
        next->setText(state == State::Succeeded ? trDde("Restart", "重新启动")
                      : state == State::ScanFailed ? trDde("Rescan", "重新扫描") : trDde("Close", "关闭"));
        break;
    }
    back->setText(state == State::Succeeded ? trDde("Return to Live", "返回 Live 桌面") : trDde("Back", "上一步"));
    back->setVisible(page == Page::Profile || page == Page::Review || state == State::Succeeded);
    back->setEnabled(controller.canGoBack());
    next->setVisible(page != Page::Progress || state == State::Succeeded || state == State::ScanFailed
                     || state == State::Disconnected || state == State::Failed);
    next->setEnabled(controller.canAdvance());
    if (notice->toPlainText() != controller.notice())
        notice->setPlainText(controller.notice());
    feedback->setCurrentIndex(controller.notice().isEmpty() ? 0 : 1);
    setEnabled(!controller.busy());
}
