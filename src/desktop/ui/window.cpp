#include "window.h"

InstallerWindow::InstallerWindow(WizardController &flow) : controller(flow), wizard(flow)
{
    setCentralWidget(&wizard);
    setWindowTitle(trDde("Install Fedora Remix DDE", "安装 Fedora Remix DDE"));
    resize(fitToScreen(this, {960, 720}));
    qApp->installEventFilter(this);
}

bool InstallerWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == qApp && event->type() == QEvent::Quit && isVisible()) {
        event->ignore();
        close();
        return true;
    }
    return DMainWindow::eventFilter(watched, event);
}

void InstallerWindow::closeEvent(QCloseEvent *event)
{
    event->ignore();
    if (wizard.dialogs.active() || !controller.mayClose() || QApplication::activePopupWidget())
        return;
    if (!controller.hasDraft()) {
        controller.close(false, false);
        return;
    }

    auto *dialog = new QDialog(this);
    dialog->setObjectName("quitConfirmation");
    dialog->setWindowTitle(trDde("Quit installer", "退出安装器"));
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(label(trDde("Quit and discard your installation settings?",
                                  "要退出安装器并放弃当前设置吗？")));
    auto *buttons = new QDialogButtonBox;
    auto *cancel = buttons->addButton(trDde("Cancel", "取消"), QDialogButtonBox::RejectRole);
    cancel->setDefault(true);
    cancel->setFocus();
    auto *quit = buttons->addButton(trDde("Discard and quit", "放弃并退出"), QDialogButtonBox::AcceptRole);
    quit->setObjectName("discard");
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    wizard.dialogs.open(dialog, [this] {
        if (controller.hasDraft())
            controller.close(true, false);
    });
}
