#pragma once

#include "reports/ReportContent.h"

#include <QByteArray>
#include <QString>

namespace loom::reports {

/// The production figures as an Excel workbook with four sheets: summary,
/// colours, yarns, and notes. Calculated values are live formulas, so changing
/// an entered number in Excel changes everything that depends on it.
[[nodiscard]] QByteArray workbook(const ReportContent& content);
[[nodiscard]] Status exportWorkbook(const ReportContent& content, const QString& path);

} // namespace loom::reports
