#ifndef PROGRESSFRAME_H
#define PROGRESSFRAME_H

#include "FramePluginInterface.h"

#include <QPointer>
#include <QDialog>

class ProgressUpdateFrame;
class ProgressFailedFrame;
class QStackedLayout;

class ProgressFrame : public FramePluginInterface
{
    Q_OBJECT
public:
    explicit ProgressFrame(QWidget *parent = nullptr);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void updateTs() override;

private slots:
    void updateView();

private:
    void updateQuestion();
    void closeQuestion();

    ProgressUpdateFrame *m_progressUpdateWidget = nullptr;
    ProgressFailedFrame *m_progressFailedWidget = nullptr;
    QStackedLayout *m_mainLayout = nullptr;
    QPointer<QDialog> m_questionDialog;
    QString m_questionId;
    bool m_showingFailed = false;
};

#endif
