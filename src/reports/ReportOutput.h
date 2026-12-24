#pragma once

#include "reports/ReportLayout.h"

#include <QList>
#include <QString>

#include <functional>

class QIODevice;
class QPrinter;

namespace loom::reports {

/// Resolution of pictures in PDF files and prints. More is not visible.
inline constexpr double kPrintPictureDpi = 300.0;

/// Text and lines stay vectors, and pictures keep their exact colours. Blocks;
/// call it on a worker thread. An existing file survives a failure.
[[nodiscard]] Status exportPdf(const ReportDocument& document, const QString& path, const OperationContext& context = {});
[[nodiscard]] Status writePdf(const ReportDocument& document, QIODevice& device, const OperationContext& context = {});

/// Paper size and orientation of the report, and the whole sheet as drawing area.
void preparePrinter(QPrinter& printer, const ReportDocument& document);

/// The pages chosen in a print dialog, in the order to print them, with copies
/// that the printer does not make itself. Counted from 0.
[[nodiscard]] QList<qsizetype> pagesToPrint(const QPrinter& printer, qsizetype pageCount);

/// Prints on the calling thread. Physical sizes are kept whatever the printer's
/// resolution. `progress` is called before each page and returns false to stop.
[[nodiscard]] Status printReport(const ReportDocument& document, QPrinter& printer, double pictureDpi,
                                 const std::function<bool(qsizetype done, qsizetype total)>& progress = {});

} // namespace loom::reports
