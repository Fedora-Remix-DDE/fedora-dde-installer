#include "ConfigProgressFrame.h"
#include "CommonFunc.h"
#include "bridge.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

ConfigProgressFrame::ConfigProgressFrame(QWidget *parent)
    : FramePluginInterface(parent)
{
    m_frameName = gFrameConfigure;
    hideBackButton();
    hideCloseButton();

    m_logoLabel = new QLabel(this);
    m_logoLabel->setFixedSize(160, 160);
    m_logoLabel->setPixmap(QPixmap(CommonFunc::getSystemLogo()).scaled(160, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    m_logoLabel->setAlignment(Qt::AlignCenter);
    m_titleLabel = new QLabel(this);
    m_titleLabel->setAlignment(Qt::AlignCenter);
    m_titleLabel->setStyleSheet("font-size:22px;font-weight:bold;");
    m_titleLabel->setWordWrap(true);
    m_progLabel = new QLabel(this);
    m_progLabel->setAlignment(Qt::AlignCenter);
    m_progLabel->setTextFormat(Qt::PlainText);
    m_progLabel->setWordWrap(true);
    m_progLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_progressWidget = new QProgressBar(this);
    m_progressWidget->setRange(0, 100);
    m_progressWidget->setValue(100);
    m_progressWidget->setFixedWidth(CommonFunc::isBigScreen() ? 500 : 380);
    m_actionButton = new QPushButton(this);
    m_actionButton->setObjectName("restartNow");
    m_actionButton->setMinimumSize(220, 36);
    m_secondaryButton = new QPushButton(this);
    m_secondaryButton->setObjectName("continueLive");
    m_secondaryButton->setMinimumSize(220, 36);
    auto *actions = new QHBoxLayout;
    actions->setSpacing(16);
    actions->addStretch();
    actions->addWidget(m_secondaryButton);
    actions->addWidget(m_actionButton);
    actions->addStretch();

    m_contentLayout->addStretch();
    m_contentLayout->addWidget(m_logoLabel, 0, Qt::AlignHCenter);
    m_contentLayout->addSpacing(20);
    m_contentLayout->addWidget(m_titleLabel);
    m_contentLayout->addSpacing(15);
    m_contentLayout->addWidget(m_progLabel);
    m_contentLayout->addSpacing(20);
    m_contentLayout->addWidget(m_progressWidget, 0, Qt::AlignHCenter);
    m_contentLayout->addStretch();
    m_contentLayout->addLayout(actions);
    m_contentLayout->addSpacing(CommonFunc::getInnerMargin());

    auto *bridge = InstallerBridge::instance();
    connect(bridge, &InstallerBridge::stateChanged, this, &ConfigProgressFrame::updateView);
    connect(bridge, &InstallerBridge::progressChanged, this, &ConfigProgressFrame::updateView);
    connect(m_actionButton, &QPushButton::clicked, this, &ConfigProgressFrame::actionClicked);
    connect(m_secondaryButton, &QPushButton::clicked, this, &ConfigProgressFrame::secondaryClicked);
}

void ConfigProgressFrame::showEvent(QShowEvent *event)
{
    FramePluginInterface::showEvent(event);
    updateView();
}

void ConfigProgressFrame::updateTs()
{
    updateView();
}

void ConfigProgressFrame::updateView()
{
    auto *bridge = InstallerBridge::instance();
    if (bridge->isComplete()) {
        m_titleLabel->setText(QCoreApplication::translate("ProgressFrame", "Fedora Remix DDE is ready"));
        m_progLabel->setText(QCoreApplication::translate("ProgressFrame", "Your account and system settings have been saved. You can restart now or continue using the live desktop."));
        m_actionButton->setText(QCoreApplication::translate("ProgressFrame", "Restart Now"));
        m_secondaryButton->setText(QCoreApplication::translate("ProgressFrame", "Continue Using Live Desktop"));
        m_progressWidget->setValue(100);
        m_progressWidget->setFormat(QCoreApplication::translate("ProgressFrame", "Configuration progress") + " %v%");
        m_actionButton->show();
        m_secondaryButton->show();
    } else {
        m_titleLabel->setText(QCoreApplication::translate("ProgressFrame", "Finishing installation"));
        m_progLabel->setText(QCoreApplication::translate("ProgressFrame", "Waiting for Anaconda to finish..."));
        m_actionButton->hide();
        m_secondaryButton->hide();
    }
    m_actionButton->setEnabled(bridge->isComplete());
    m_secondaryButton->setEnabled(bridge->isComplete());
}

void ConfigProgressFrame::actionClicked()
{
    if (!InstallerBridge::instance()->isComplete())
        return;
    m_actionButton->setEnabled(false);
    m_secondaryButton->setEnabled(false);
    InstallerBridge::instance()->requestClose(true);
}

void ConfigProgressFrame::secondaryClicked()
{
    if (!InstallerBridge::instance()->isComplete())
        return;
    m_actionButton->setEnabled(false);
    m_secondaryButton->setEnabled(false);
    InstallerBridge::instance()->requestClose(false);
}
