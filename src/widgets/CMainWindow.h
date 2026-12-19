#ifndef CMAINWINDOW_H
#define CMAINWINDOW_H

#include "structs.h"

#include <QFrame>
#include <QMainWindow>
#include <QLabel>
#include <QList>
#include <QTranslator>

class QHBoxLayout;
class QStackedWidget;
class FramePluginInterface;
class PageIndicator;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);

    bool loadFrames();
    void setTranslator(QTranslator *trans) { m_translator = trans; }

    void initUI();
    void setPluginSize();
    void showInstallerFullScreen();

    bool eventFilter(QObject *watched, QEvent *event) override;

protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private slots:
    void initTranslator(const QString &locale);

private:
    int currentIndex() const;
    void showFrame(int index);
    void updateNavigation();
    void updateTs();
    void syncBridgeState();

    bool m_framesLoaded = false;
    bool m_fullScreenOnExpose = false;
    QLabel *m_titleLabel = nullptr;
    QHBoxLayout *m_headerLayout = nullptr;
    QStackedWidget *m_pluginWidget = nullptr;
    PageIndicator *m_pageWidgets = nullptr;
    QTranslator *m_translator = nullptr;
    QList<FramePluginInterface *> m_frames;
};

#endif
