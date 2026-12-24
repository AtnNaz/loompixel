#pragma once

#include <QLineEdit>
#include <QString>

#include <optional>

namespace loom::ui {

/// A number that may be absent. Spin boxes cannot be empty, and a zero or a
/// typical value in their place would look like something the user had entered.
class NumberEdit final : public QLineEdit {
    Q_OBJECT

public:
    explicit NumberEdit(QWidget* parent = nullptr);

    /// Limits for what is accepted; `whole` refuses fractions.
    void setLimits(double minimum, double maximum, bool whole = false);
    /// A text that is being typed stays unless the value is a new one.
    void setValue(std::optional<double> value);
    /// Also drops a text that is being typed.
    void reset();
    [[nodiscard]] std::optional<double> value() const { return m_value; }
    [[nodiscard]] bool isInvalid() const { return m_invalid; }

Q_SIGNALS:
    /// The user has entered another valid value, or removed it.
    void valueEdited();

private:
    void finish();
    void setInvalid(bool invalid);

    std::optional<double> m_value;
    double m_minimum = 0.0;
    double m_maximum = 0.0;
    bool m_whole = false;
    bool m_invalid = false;
    QString m_help;
};

/// In the language and with the decimal point of the user, without separators
/// between thousands.
[[nodiscard]] QString plainNumber(double value);
/// Nothing if the text is not a number.
[[nodiscard]] std::optional<double> parseNumber(const QString& text);

/// Makes the text field that is in use apply its content, as if it was left.
void commitFocusedEditor();

} // namespace loom::ui
