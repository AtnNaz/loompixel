#include "ui/features/ProductionWidgets.h"

#include <QApplication>
#include <QLocale>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPointer>

#include <cmath>

namespace loom::ui {

QString plainNumber(double value)
{
    QLocale locale;
    locale.setNumberOptions(QLocale::OmitGroupSeparator);
    return locale.toString(value, 'g', 12);
}

std::optional<double> parseNumber(const QString& text)
{
    bool ok = false;
    const double value = QLocale().toDouble(text.trimmed(), &ok);
    return ok && std::isfinite(value) ? std::optional<double>(value) : std::nullopt;
}

void commitFocusedEditor()
{
    const QPointer<QWidget> editor = QApplication::focusWidget();
    if (!qobject_cast<QLineEdit*>(editor) && !qobject_cast<QPlainTextEdit*>(editor))
        return;
    editor->clearFocus();
    if (editor && editor->isVisible())
        editor->setFocus();
}

NumberEdit::NumberEdit(QWidget* parent) : QLineEdit(parent)
{
    setPlaceholderText(tr("not entered"));
    setMinimumWidth(70);
    connect(this, &QLineEdit::editingFinished, this, &NumberEdit::finish);
    connect(this, &QLineEdit::textEdited, this, [this] { setInvalid(false); });
}

void NumberEdit::setLimits(double minimum, double maximum, bool whole)
{
    m_minimum = minimum;
    m_maximum = maximum;
    m_whole = whole;
}

void NumberEdit::setValue(std::optional<double> value)
{
    if (value == m_value)
        return;
    m_value = value;
    setText(value ? plainNumber(*value) : QString());
    setInvalid(false);
}

void NumberEdit::reset()
{
    m_value.reset();
    clear();
    setModified(false);
    setInvalid(false);
}

void NumberEdit::finish()
{
    if (!isModified())
        return;
    std::optional<double> value;
    if (!text().trimmed().isEmpty()) {
        value = parseNumber(text());
        if (!value || *value < m_minimum || *value > m_maximum || (m_whole && *value != std::floor(*value))) {
            setInvalid(true);
            return;
        }
    }
    setModified(false);
    if (value == m_value) {
        setText(value ? plainNumber(*value) : QString());
        return;
    }
    m_value = value;
    setText(value ? plainNumber(*value) : QString());
    Q_EMIT valueEdited();
}

void NumberEdit::setInvalid(bool invalid)
{
    if (invalid == m_invalid)
        return;
    m_invalid = invalid;
    if (invalid) {
        m_help = toolTip();
        setToolTip((m_whole ? tr("Enter a whole number from %1 to %2, or leave the field empty.")
                            : tr("Enter a number from %1 to %2, or leave the field empty."))
                       .arg(plainNumber(m_minimum), plainNumber(m_maximum)));
        QPalette colors = palette();
        colors.setColor(QPalette::Text, QColor(0xD0, 0x30, 0x30));
        setPalette(colors);
    } else {
        setToolTip(m_help);
        setPalette(QPalette());
    }
}

} // namespace loom::ui
