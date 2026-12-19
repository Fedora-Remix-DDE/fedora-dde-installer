#include "bridge.h"
#include "transport/client.h"
#include "CommonFunc.h"
#include "CMainWindow.h"

#include <DApplication>
#include <QFont>
#include <QDialog>
#include <QMessageBox>
#include <QProcess>
#include <QTimer>
#include <QTranslator>
#include <cstdio>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

DWIDGET_USE_NAMESPACE

int main(int argc, char **argv)
{
    if (geteuid() == 0)
        return 1;
    umask(0077);
    const struct rlimit coreLimit = {0, 0};
    if (setrlimit(RLIMIT_CORE, &coreLimit) != 0
            || prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) != 0) {
        std::fprintf(stderr, "Fedora DDE Installer: cannot disable password-bearing process dumps.\n");
        return 1;
    }

    DApplication::setAttribute(Qt::AA_Use96Dpi);
    DApplication app(argc, argv);
    app.setApplicationName("fedora-dde-installer");
    app.setApplicationDisplayName(QObject::tr("Fedora Remix DDE Installer"));

    QFont font(app.font());
    font.setPixelSize(CommonFunc::getSettingsInt("DI_SYSTEM_FONT_SIZE_CONFIG"));
    font.setFamily(CommonFunc::getUIDefaultFont());
    app.setFont(font);

    qputenv("DTK_USE_SEMAPHORE_SINGLEINSTANCE", "1");
    if (!app.setSingleInstance("org.fedoradde.installer.desktop"))
        return 0;
    app.setWindowIcon(QIcon::fromTheme("fedora-dde-installer"));

    QTranslator translator;
    const QString locale = CommonFunc::getSettingsString("DI_LOCALE");
    translator.load(QString("%1/fedora-dde-installer-%2.qm")
                    .arg(CommonFunc::getSystemEnv(DI_I18N_DIR_ENV), locale));
    app.installTranslator(&translator);

    auto *bridge = InstallerBridge::instance();
    MainWindow window;
    window.setTranslator(&translator);
    app.installEventFilter(&window);
    if (!window.loadFrames()) {
        QCoreApplication::exit(EXIT_FAILURE);
        return EXIT_FAILURE;
    }

    SessionClient client(bridge->controller(), {"/run/fedora-dde-installer", 0}, {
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
    window.showInstallerFullScreen();
    QTimer::singleShot(0, &client, &SessionClient::start);
    return app.exec();
}
