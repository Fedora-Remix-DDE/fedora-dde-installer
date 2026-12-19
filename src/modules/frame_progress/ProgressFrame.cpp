#include "ProgressFrame.h"
#include "ProgressUpdateFrame.h"
#include "ProgressFailedFrame.h"
#include "globals.h"
#include "CommonFunc.h"
#include "bridge.h"

#include <DDialog>
#include <QHideEvent>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedLayout>

ProgressFrame::ProgressFrame(QWidget *parent)
    : FramePluginInterface(parent)
{
    m_frameName = gFrameInstall;
    hideBackButton();
    hideCloseButton();
    m_progressUpdateWidget = new ProgressUpdateFrame(nullptr);
    m_progressFailedWidget = new ProgressFailedFrame;

    m_mainLayout = new QStackedLayout;
    m_mainLayout->setSpacing(0);
    m_mainLayout->setContentsMargins(0, 0, 0, 0);
    m_mainLayout->addWidget(m_progressUpdateWidget);
    m_mainLayout->addWidget(m_progressFailedWidget);
    m_mainLayout->setCurrentWidget(m_progressUpdateWidget);
    m_contentLayout->addLayout(m_mainLayout);

    auto *bridge = InstallerBridge::instance();
    connect(bridge, &InstallerBridge::stateChanged, this, &ProgressFrame::updateView);
    connect(bridge, &InstallerBridge::progressChanged, this, &ProgressFrame::updateView);
    connect(bridge, &InstallerBridge::questionChanged, this, &ProgressFrame::updateView);
    updateView();
}

void ProgressFrame::showEvent(QShowEvent *event)
{
    FramePluginInterface::showEvent(event);
    updateView();
    if (m_mainLayout->currentWidget() == m_progressUpdateWidget && m_progressUpdateWidget->progressWidget())
        Q_EMIT m_progressUpdateWidget->startAnime();
}

void ProgressFrame::hideEvent(QHideEvent *event)
{
    closeQuestion();
    FramePluginInterface::hideEvent(event);
}

void ProgressFrame::updateTs()
{
    m_progressUpdateWidget->updateTS();
    updateView();
}

void ProgressFrame::updateView()
{
    auto *bridge = InstallerBridge::instance();
    if (bridge->isFailed()) {
        m_showingFailed = true;
        m_progressFailedWidget->showLog(bridge->failureMessage());
        m_mainLayout->setCurrentWidget(m_progressFailedWidget);
        closeQuestion();
        return;
    }
    m_showingFailed = false;
    m_mainLayout->setCurrentWidget(m_progressUpdateWidget);
    if (auto *bar = m_progressUpdateWidget->progressWidget()) {
        bar->setValue(bridge->progressPercent());
    }
    m_progressUpdateWidget->setProgressStatus(bridge->progressLabel());
    updateQuestion();
}

void ProgressFrame::updateQuestion()
{
    auto *bridge = InstallerBridge::instance();
    const QString id = bridge->questionId();
    if (id.isEmpty()) {
        closeQuestion();
        return;
    }
    if (id == m_questionId && m_questionDialog)
        return;
    closeQuestion();
    m_questionId = id;
    auto *dialog = new DDialog(this);
    dialog->setWindowFlags(Qt::Dialog | Qt::WindowTitleHint);
    dialog->setTitle(tr("Anaconda needs your decision"));
    dialog->setMessage(bridge->questionText());
    dialog->setWordWrapMessage(true);
    dialog->addButton(tr("No"));
    dialog->addButton(tr("Yes"), true, DDialog::ButtonRecommend);
    connect(dialog, &DDialog::buttonClicked, this, [this, bridge, dialog](int index, const QString &) {
        if (index == 1 || index == 0) {
            const bool answer = index == 1;
            dialog->close();
            m_questionDialog.clear();
            m_questionId.clear();
            bridge->answerQuestion(answer);
        }
    });
    connect(dialog, &QDialog::finished, this, [this, dialog] {
        if (m_questionDialog == static_cast<QDialog *>(dialog)) {
            m_questionDialog.clear();
            m_questionId.clear();
        }
    });
    m_questionDialog = dialog;
    dialog->open();
}

void ProgressFrame::closeQuestion()
{
    if (m_questionDialog) {
        QDialog *dialog = m_questionDialog.data();
        m_questionDialog.clear();
        m_questionId.clear();
        dialog->close();
        dialog->deleteLater();
    }
    m_questionId.clear();
}
