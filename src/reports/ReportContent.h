#pragma once

#include "core/Result.h"
#include "document/DocumentState.h"
#include "operations/Operation.h"
#include "production/ProductionAnalysis.h"
#include "production/ProductionData.h"

#include <QDateTime>
#include <QImage>
#include <QLocale>
#include <QSize>
#include <QString>

#include <cstdint>
#include <memory>

namespace loom::reports {

/// A value with its unit, or "Not available".
[[nodiscard]] QString quantityText(const production::Quantity& quantity, const QLocale& locale);

/// What a report says besides the design itself.
struct ReportInfo {
    QString fileName;    ///< of the project, without folder; or the name of an unsaved design
    QString application; ///< name and version of the program
    QDateTime time;      ///< printed as the date of the report
    QLocale locale;
};

/// Everything a report can show, collected once. Never changes afterwards, so
/// pages can be drawn from several threads.
struct ReportContent {
    DocumentState state;
    ReportInfo info;
    production::Measurement design;
    production::ProductionData data;
    production::ProductionResult production;
    QString dataProblem; ///< why the production data could not be read, or empty

    [[nodiscard]] QString title() const; ///< of the design, or the name of its file
    [[nodiscard]] QString author() const { return QString::fromStdString(state.metadata.author); }
    [[nodiscard]] QString date() const;
    [[nodiscard]] QString valueText(const production::Quantity& quantity) const { return quantityText(quantity, info.locale); }
    [[nodiscard]] QString number(double value, int decimals) const { return info.locale.toString(value, 'f', decimals); }
    [[nodiscard]] QString kindText(production::ValueKind kind) const;
    [[nodiscard]] QString yarnName(production::YarnId yarn) const;
};
using ReportContentPtr = std::shared_ptr<const ReportContent>;

/// Counts colours, so call it on a worker thread.
[[nodiscard]] Result<ReportContentPtr> collectContent(DocumentState state, ReportInfo info,
                                                      const OperationContext& context = {});

/// A part of the design, or of its endless repeat, as a picture on white.
struct PictureSource {
    Rect area;               ///< design pixels; for a repeat, pixels of the repeat
    std::uint64_t colorway = 0; ///< 0: the colours of the design
    bool repeat = false;
};
/// Draws at most as many pixels as the source has. Full size shows the exact
/// colours; reduced pictures average them. Null when out of memory or cancelled.
[[nodiscard]] QImage renderPicture(const ReportContent& content, const PictureSource& source, QSize wanted,
                                   const OperationContext& context = {});

/// How many copies of the design a repeat of this many columns and rows covers.
[[nodiscard]] Rect repeatArea(const ReportContent& content, int columns, int rows);

} // namespace loom::reports
