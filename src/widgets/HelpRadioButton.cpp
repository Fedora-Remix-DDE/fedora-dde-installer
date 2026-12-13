#include "HelpRadioButton.h"

HelpRadioButton::HelpRadioButton(QWidget *parent)
    : QRadioButton(parent)
{
}

void HelpRadioButton::addHelpText(const QString &title, const QString &description)
{
    setToolTip(QStringLiteral("<b>%1</b><br>%2")
                   .arg(title.toHtmlEscaped(), description.toHtmlEscaped()));
}
