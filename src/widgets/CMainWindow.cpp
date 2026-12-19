#include "CMainWindow.h"
#include "CommonFunc.h"
#include "bridge.h"
#include "globals.h"
#include "PageIndicator.h"
#include "FramePluginInterface.h"
#include "SelectLanguageFrame.h"
#include "PartitionNavFrame.h"
#include "UserInfoFrame.h"
#include "RegionFormatFrame.h"
#include "InstallPrepare.h"
#include "ProgressFrame.h"
#include "ConfigProgressFrame.h"

#include <DFontSizeManager>
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QShortcut>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowFlag(Qt::FramelessWindowHint);
    initUI();
}

void MainWindow::initUI()
{
    QWidget *centerWidget = new QWidget;
    QVBoxLayout *main_layout = new QVBoxLayout(centerWidget);
    main_layout->setContentsMargins(0, 0, 0, 0);
    main_layout->setSpacing(0);

    m_headerLayout = new QHBoxLayout;
    auto *headLayout = m_headerLayout;
    headLayout->setContentsMargins(60, 0, 60, 0);
    QWidget *logoWidget = new QWidget;
    QVBoxLayout *logoLayout = new QVBoxLayout;
    logoLayout->setContentsMargins(0, 40, 0, 0);
    logoLayout->setSpacing(0);
    logoWidget->setLayout(logoLayout);
    QLabel *logoLabel = new QLabel;
    logoLabel->setPixmap(QPixmap(CommonFunc::getSystemLogo()).scaledToHeight(24, Qt::SmoothTransformation));
    logoLayout->addWidget(logoLabel, 0, Qt::AlignTop | Qt::AlignLeft);

    QWidget *titleWidget = new QWidget;
    QVBoxLayout *titleLayout = new QVBoxLayout;
    if (CommonFunc::isBigScreen()) {
        titleLayout->setContentsMargins(0, 0, 0, 40);
    } else {
        titleLayout->setContentsMargins(0, 0, 0, 10);
    }
    titleLayout->setSpacing(0);
    titleWidget->setLayout(titleLayout);
    m_titleLabel = new QLabel;
    if (CommonFunc::isBigScreen())
        m_titleLabel->setContentsMargins(0, 40, 0, 0);
    else
        m_titleLabel->setContentsMargins(0, 10, 0, 0);
    DFontSizeManager::instance()->bind(m_titleLabel, DFontSizeManager::T2);
    m_titleLabel->setStyleSheet("color:white");
    titleLayout->addWidget(m_titleLabel, 0, Qt::AlignBottom | Qt::AlignHCenter);

    headLayout->addWidget(logoWidget);
    headLayout->addWidget(titleWidget);
    headLayout->addWidget(new QWidget);

    QHBoxLayout *midLayout = new QHBoxLayout;
    midLayout->setContentsMargins(0, 0, 0, 0);
    m_pluginWidget = new QStackedWidget;
    m_pluginWidget->setObjectName("pages");
    m_pluginWidget->setFixedSize(CommonFunc::getShowSize());
    midLayout->addWidget(m_pluginWidget, 0, Qt::AlignCenter);

    QHBoxLayout *bottomLayout = new QHBoxLayout;
    m_pageWidgets = new PageIndicator;
    m_pageWidgets->setFixedWidth(CommonFunc::getShowSize().width());
    bottomLayout->addWidget(m_pageWidgets, 0, Qt::AlignCenter);
    connect(m_pluginWidget, &QStackedWidget::currentChanged, m_pageWidgets, &PageIndicator::setCurrentPage);
    connect(m_pluginWidget, &QStackedWidget::currentChanged, this, &MainWindow::setPluginSize);

    main_layout->addLayout(headLayout);
    main_layout->addLayout(midLayout);
    main_layout->addLayout(bottomLayout);
    setCentralWidget(centerWidget);
    updateTs();
}

void MainWindow::setPluginSize()
{
    QSize pageSize = CommonFunc::getShowSize();
    if (auto *frame = qobject_cast<FramePluginInterface *>(m_pluginWidget->currentWidget());
            frame && frame->frameName() == gFramePartition) {
        if (const QScreen *output = screen()) {
            const QSize displaySize = output->size();
            const int headerAndFooter = m_headerLayout->sizeHint().height() + m_pageWidgets->height();
            pageSize.setWidth(qBound(1, displaySize.width() - 48, 1200));
            pageSize.setHeight(qBound(1, displaySize.height() - headerAndFooter - 24, 840));
        }
    }
    if (m_pluginWidget->maximumSize() != pageSize) {
        m_pluginWidget->setFixedSize(pageSize);
        m_pageWidgets->setFixedWidth(pageSize.width());
    }
}

void MainWindow::showInstallerFullScreen()
{
    if (const QScreen *output = screen())
        setGeometry(output->geometry());
    m_fullScreenOnExpose = true;
    show();
}

bool MainWindow::loadFrames()
{
    if (m_framesLoaded)
        return true;
    m_frames << new SelectLanguageFrame
             << new PartitionNavFrame
             << new UserInfoFrame
             << new RegionFormatFrame
             << new InstallPrepare
             << new ProgressFrame
             << new ConfigProgressFrame;
    auto *bridge = InstallerBridge::instance();
    for (int i = 0; i < m_frames.size(); ++i) {
        FramePluginInterface *frame = m_frames.at(i);
        if (!frame->load()) {
            qCritical() << "A required installation page could not be loaded";
            return false;
        }
        m_pluginWidget->addWidget(frame);
        connect(frame, &FramePluginInterface::next, this, [this, frame, i] {
            auto *b = InstallerBridge::instance();
            if (m_pluginWidget->currentWidget() != frame)
                return;
            // InstallPrepare emits next only after the commit request was accepted;
            // at that point the controller is intentionally busy waiting for its reply.
            if (i != 4 && b->controller().busy())
                return;
            if (i == 3) {
                showFrame(4);
                QTimer::singleShot(0, this, [b] {
                    if (b->controller().state() == SessionState::Ready && !b->controller().busy())
                        b->requestPreview();
                });
            } else if (i == 4) {
                showFrame(5);
            } else if (i + 1 < m_frames.size()) {
                showFrame(i + 1);
            }
        });
        connect(frame, &FramePluginInterface::back, this, [this, frame, i] {
            auto *b = InstallerBridge::instance();
            if (m_pluginWidget->currentWidget() != frame || b->controller().busy())
                return;
            if (i == 4)
                b->requestBackFromPreview();
            if (i > 0)
                showFrame(i - 1);
        });
        connect(frame, &FramePluginInterface::onChangeLanguage, this, &MainWindow::initTranslator);
    }
    m_pageWidgets->setPageCount(m_frames.size());
    m_pageWidgets->setCurrentPage(0);
    m_pluginWidget->setCurrentIndex(0);
    updateNavigation();
    m_framesLoaded = true;

    connect(bridge, &InstallerBridge::stateChanged, this, &MainWindow::syncBridgeState);
    connect(bridge, &InstallerBridge::languageChanged, this, &MainWindow::initTranslator);
    connect(bridge, &InstallerBridge::catalogChanged, this, &MainWindow::updateNavigation);
    connect(bridge, &InstallerBridge::previewChanged, this, &MainWindow::updateNavigation);
    syncBridgeState();
    return true;
}

int MainWindow::currentIndex() const
{
    return m_pluginWidget ? m_pluginWidget->currentIndex() : -1;
}

void MainWindow::showFrame(int index)
{
    if (index < 0 || index >= m_frames.size())
        return;
    m_pluginWidget->setCurrentIndex(index);
    setPluginSize();
    updateNavigation();
}

void MainWindow::updateNavigation()
{
    auto *bridge = InstallerBridge::instance();
    const int index = currentIndex();
    if (index < 0 || index >= m_frames.size())
        return;
    if (auto *language = qobject_cast<SelectLanguageFrame *>(m_frames.at(0)))
        Q_UNUSED(language);
    for (int i = 0; i < m_frames.size(); ++i) {
        FramePluginInterface *frame = m_frames.at(i);
        if (i == 0 || i == 5 || i == 6)
            frame->hideBackButton();
        else
            frame->showBackButton();
        if (i == 5 || i == 6)
            frame->hideCloseButton();
    }
    const auto state = bridge->controller().state();
    if (state == SessionState::Installing || state == SessionState::Closing) {
        if (m_frames.size() > 5)
            m_frames.at(5)->hideCloseButton();
    }
}

void MainWindow::syncBridgeState()
{
    auto *bridge = InstallerBridge::instance();
    const auto state = bridge->controller().state();
    if (state == SessionState::Succeeded) {
        if (currentIndex() != 6)
            showFrame(6);
    } else if (state == SessionState::Failed || state == SessionState::Disconnected) {
        if (currentIndex() != 5)
            showFrame(5);
    } else if (state == SessionState::Installing) {
        if (currentIndex() != 5)
            showFrame(5);
    } else if (state == SessionState::Ready && currentIndex() == 5
               && !bridge->controller().busy()) {
        showFrame(4);
        QTimer::singleShot(0, this, [bridge] {
            if (bridge->controller().state() == SessionState::Ready && !bridge->controller().busy())
                bridge->requestPreview();
        });
    }
    updateNavigation();
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange)
        this->updateTs();
    return QWidget::changeEvent(event);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    if (currentIndex() >= 0)
        setPluginSize();
}

void MainWindow::initTranslator(const QString &locale)
{
    if (!m_translator)
        return;
    const QString tsFile = QString("%1/fedora-dde-installer-%2.qm")
            .arg(CommonFunc::getSystemEnv(DI_I18N_DIR_ENV), locale);
    const bool loaded = m_translator->load(tsFile);
    qInfo() << "set translator to:" << tsFile << loaded;
    updateTs();
    for (auto *frame : std::as_const(m_frames)) {
        QEvent event(QEvent::LanguageChange);
        QCoreApplication::sendEvent(frame, &event);
    }
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Quit
            && !CommonFunc::installWorkflow().canExit()) {
        qInfo() << "Ignoring quit request while the installation is active";
        return true;
    }
    if (m_fullScreenOnExpose && event->type() == QEvent::Expose) {
        QWindow *surface = windowHandle();
        if (surface && watched == surface && surface->isExposed()) {
            m_fullScreenOnExpose = false;
            QTimer::singleShot(0, this, &QWidget::showFullScreen);
        }
    }
    if (event->type() == QEvent::MouseButtonPress) {
        auto *mouseEv = dynamic_cast<QMouseEvent *>(event);
        if (mouseEv && mouseEv->button() == Qt::RightButton)
            return true;
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    event->ignore();
    if (auto *bridge = InstallerBridge::instance(); bridge && bridge->controller().mayClose()) {
        if (CommonFunc::installWorkflow().canExit())
            bridge->requestQuit();
    }
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
}

void MainWindow::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QPixmap bgPixmap(CommonFunc::getMainGifAnimations());
    painter.drawPixmap(0, 0, width(), height(), bgPixmap);
    QMainWindow::paintEvent(event);
}

void MainWindow::updateTs()
{
    const QString title = tr("Fedora Remix DDE Installer");
    if (m_titleLabel)
        m_titleLabel->setText(title);
    setWindowTitle(title);
}
