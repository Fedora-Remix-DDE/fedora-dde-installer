#ifndef FEDORA_DDE_CONFIGURATION_PROGRESS_FRAME_H
#define FEDORA_DDE_CONFIGURATION_PROGRESS_FRAME_H

#include "FramePluginInterface.h"

class QLabel;
class QPushButton;
class QProgressBar;

class ConfigProgressFrame : public FramePluginInterface {
    Q_OBJECT
public:
    explicit ConfigProgressFrame(QWidget *parent = nullptr);

protected:
    void showEvent(QShowEvent *event) override;
    void updateTs() override;

private:
    void updateView();
    void actionClicked();
    void secondaryClicked();

    QLabel *m_logoLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_progLabel = nullptr;
    QProgressBar *m_progressWidget = nullptr;
    QPushButton *m_actionButton = nullptr;
    QPushButton *m_secondaryButton = nullptr;
};

#endif
