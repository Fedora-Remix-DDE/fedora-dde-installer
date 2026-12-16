#pragma once

#include "core/controller.h"
#include <QtWidgets>
#include <functional>

inline QString amount(qint64 bytes)
{
    return bytes >= 0 ? QLocale().formattedDataSize(bytes) : QString("—");
}

inline QString describe(const Device &d)
{
    QStringList parts{d.id, d.path, d.type, d.fs, d.label, amount(d.bytes), d.model, d.serial, d.wwn, d.uuid};
    parts.removeAll("");
    return parts.join("  ·  ").simplified();
}

inline QPlainTextEdit *textPanel(const char *name, const QString &description)
{
    auto *panel = new QPlainTextEdit;
    panel->setObjectName(name);
    panel->setAccessibleName(description);
    panel->setReadOnly(true);
    panel->setTabChangesFocus(true);
    panel->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    panel->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    return panel;
}

inline QLabel *label(const QString &text)
{
    auto *result = new QLabel(text);
    result->setTextFormat(Qt::PlainText);
    result->setWordWrap(true);
    result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return result;
}

inline QLineEdit *secret(const QString &name)
{
    auto *edit = new QLineEdit;
    edit->setObjectName(name);
    edit->setEchoMode(QLineEdit::Password);
    return edit;
}

// Wheel events over a closed selector belong to its surrounding scroll area.
// In particular, scrolling must never switch from free space to erase.
class Choice final : public QComboBox
{
public:
    explicit Choice(const char *name)
    {
        setObjectName(name);
        setSizeAdjustPolicy(AdjustToMinimumContentsLengthWithIcon);
        setMinimumContentsLength(8);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(this, &QComboBox::currentTextChanged, this, [this](const QString &text) {
            setToolTip(Qt::convertFromPlainText(text));
        });
    }

    void addDevice(const QString &text, const QString &id)
    {
        addItem(text, id);
        setItemData(count() - 1, Qt::convertFromPlainText(text), Qt::ToolTipRole);
    }

protected:
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }
};

inline QSize fitToScreen(QWidget *window, QSize preferred)
{
    auto available = window->screen()->availableGeometry().size() - QSize(32, 48);
    return preferred.boundedTo(available.expandedTo(QSize(1, 1)));
}

inline void options(QComboBox *box, const QStringList &items, QString current = {})
{
    box->clear();
    box->addItems(items);
    if (items.contains(current))
        box->setCurrentText(current);
}

class CheckBox final : public QCheckBox
{
public:
    explicit CheckBox(const QString &text) : QCheckBox(text)
    {
        // The non-animated Chameleon renderer relies on a "checked" theme
        // icon. Some Live themes omit it, leaving a checked control blank.
        if (style()->name().compare("chameleon", Qt::CaseInsensitive) == 0 && !QIcon::hasThemeIcon("checked")) {
            if (auto *fallback = QStyleFactory::create("Fusion")) {
                fallback->setParent(this);
                setStyle(fallback);
            }
        }
    }
};

class DialogHost final : public QObject
{
public:
    bool active() const { return !current.isNull(); }
    void dismiss();
    void open(QDialog *dialog, std::function<void()> accepted);

private:
    QPointer<QDialog> current;
};
