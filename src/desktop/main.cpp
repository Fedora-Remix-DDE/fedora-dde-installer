#include "transport/client.h"
#include "ui/window.h"

#include <DApplication>
#include <unistd.h>

DWIDGET_USE_NAMESPACE

int main(int argc, char **argv)
{
    if (geteuid() == 0)
        return 1;
    DApplication app(argc, argv);
    app.setApplicationName("fedora-dde-installer");
    if (!app.setSingleInstance("org.fedoradde.installer.desktop"))
        return 0;
    app.setWindowIcon(QIcon::fromTheme("fedora-dde-installer"));

    WizardController flow;
    InstallerWindow window(flow);
    SessionClient client(flow, {"/run/fedora-dde-installer", 0}, {
        [] { return QProcess::startDetached("/usr/bin/pkexec", {"/usr/libexec/fedora-dde-installer/session"}); },
        [] { return QProcess::startDetached("/usr/bin/systemctl", {"reboot"}); }
    });
    QObject::connect(&client, &SessionClient::finished, &window, [&window](int code, const QString &warning) {
        if (warning.isEmpty())
            return qApp->exit(code);
        auto *box = new QMessageBox(QMessageBox::Warning, "Anaconda", warning, QMessageBox::Ok, &window);
        box->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(box, &QDialog::finished, &window, [code] { qApp->exit(code); });
        box->open();
    });
    window.show();
    QTimer::singleShot(0, &client, &SessionClient::start);
    return app.exec();
}
