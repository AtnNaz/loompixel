#pragma once

#include <QByteArray>
#include <QColor>
#include <QDateTime>
#include <QList>
#include <QMap>
#include <QString>

#include <utility>
#include <variant>

namespace loom::reports {

struct XlsxStyle {
    bool bold = false;
    bool wrap = false;
    double size = 11.0; ///< points
    QString format;     ///< Excel number format such as "0.00%", empty for the general one
    QColor fill;        ///< invalid: none
    friend bool operator==(const XlsxStyle&, const XlsxStyle&) = default;
};

/// A cell with a number, a text, or a formula and its value. Text always stays
/// text: only `formula` can hold one.
struct XlsxCell {
    std::variant<std::monostate, double, QString> value;
    QString formula; ///< without the equals sign; `value` is its present result
    XlsxStyle style;
};

/// Rows and columns count from 1, as in Excel.
class XlsxSheet {
public:
    explicit XlsxSheet(QString name) : m_name(std::move(name)) {}

    void set(int row, int column, XlsxCell cell);
    void setText(int row, int column, const QString& text, const XlsxStyle& style = {});
    void setNumber(int row, int column, double number, const QString& format = {}, bool bold = false);
    void setFormula(int row, int column, const QString& formula, double result, const QString& format = {}, bool bold = false);

    QList<double> columnWidths; ///< in characters
    int frozenRows = 0;         ///< stay in view when scrolling

    [[nodiscard]] const QString& name() const { return m_name; }
    [[nodiscard]] const QMap<int, QMap<int, XlsxCell>>& rows() const { return m_rows; }
    /// "B7"
    [[nodiscard]] static QString address(int row, int column);
    /// The quoted name with "!", to put before an address used on another sheet.
    [[nodiscard]] QString prefix() const;
    [[nodiscard]] QString reference(int row, int column) const { return prefix() + address(row, column); }

private:
    QString m_name;
    QMap<int, QMap<int, XlsxCell>> m_rows;
};

struct XlsxProperties {
    QString title;
    QString author;
    QString application;
    QDateTime created;
};

/// `wanted` as Excel allows it: at most 31 characters and none of []:*?/\ .
[[nodiscard]] QString validSheetName(const QString& wanted);

/// A complete .xlsx file (Office Open XML). Sheet names must be valid and
/// different from each other.
[[nodiscard]] QByteArray writeXlsx(const QList<XlsxSheet>& sheets, const XlsxProperties& properties);

} // namespace loom::reports
