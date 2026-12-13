

#ifndef DEEPIN_INSTALLER_HELPRADIOBUTTON_H
#define DEEPIN_INSTALLER_HELPRADIOBUTTON_H

#include <QRadioButton>

class HelpRadioButton : public QRadioButton
{
    Q_OBJECT
public:
    explicit HelpRadioButton(QWidget *parent = nullptr);
    void addHelpText(const QString &title, const QString &description);
};



#endif //DEEPIN_INSTALLER_HELPRADIOBUTTON_H
