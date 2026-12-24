#include "reports/ReportOutput.h"

#include "files/SaveFile.h"

#include <QIODevice>
#include <QPainter>
#include <QPdfWriter>
#include <QPrinter>

#include <algorithm>
#include <utility>

namespace loom::reports {
namespace {

Error pictureError(const OperationContext& context)
{
    return context.isCancelled() ? cancelledError()
                                 : Error{ErrorCode::OutOfMemory, "There is not enough memory for the pictures of the report."};
}

} // namespace

Status writePdf(const ReportDocument& document, QIODevice& device, const OperationContext& context)
{
    QPdfWriter writer(&device);
    writer.setResolution(static_cast<int>(kDotsPerInch));
    writer.setPageLayout(document.pageLayout);
    writer.setPageMargins(QMarginsF());
    writer.setTitle(document.title);
    writer.setCreator(document.content->info.application);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    writer.setAuthor(document.author);
#endif
    QPainter painter;
    if (!painter.begin(&writer))
        return Error{ErrorCode::WriteFailed, "The PDF file could not be started."};
    for (qsizetype i = 0; i < document.pages.size(); ++i) {
        if (context.isCancelled())
            return cancelledError();
        if (i > 0 && !writer.newPage())
            return Error{ErrorCode::WriteFailed, "A page could not be written."};
        if (!paintPage(painter, document, i, 1.0, kPrintPictureDpi, context))
            return pictureError(context);
        context.report(double(i + 1) / double(document.pages.size()));
    }
    if (!painter.end())
        return Error{ErrorCode::WriteFailed, "The PDF file could not be finished."};
    return okStatus();
}

Status exportPdf(const ReportDocument& document, const QString& path, const OperationContext& context)
{
    SaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    if (const Status status = writePdf(document, file, context); !status)
        return status;
    if (!file.commit())
        return Error{ErrorCode::WriteFailed, file.errorString().toStdString()};
    return okStatus();
}

void preparePrinter(QPrinter& printer, const ReportDocument& document)
{
    printer.setFullPage(true);
    // In standard mode Qt refuses margins smaller than the unprintable edge of a
    // real printer, and with them the page size and the orientation.
    QPageLayout layout = document.pageLayout;
    layout.setMode(QPageLayout::FullPageMode);
    printer.setPageLayout(layout);
    printer.setFullPage(true); // the layout brings its own mode
    printer.setDocName(document.title);
    printer.setCreator(document.content->info.application);
}

QList<qsizetype> pagesToPrint(const QPrinter& printer, qsizetype pageCount)
{
    qsizetype first = 1;
    qsizetype last = pageCount;
    if (printer.printRange() == QPrinter::PageRange && printer.fromPage() > 0) {
        first = printer.fromPage();
        last = std::min<qsizetype>(printer.toPage() > 0 ? printer.toPage() : pageCount, pageCount);
    }
    QList<qsizetype> pages;
    for (qsizetype page = first; page <= last; ++page)
        pages << page - 1;
    if (printer.pageOrder() == QPrinter::LastPageFirst)
        std::reverse(pages.begin(), pages.end());
    const int copies = printer.supportsMultipleCopies() ? 1 : std::max(1, printer.copyCount());
    QList<qsizetype> result;
    if (printer.collateCopies()) {
        for (int copy = 0; copy < copies; ++copy)
            result << pages;
    } else {
        for (const qsizetype page : std::as_const(pages))
            result.resize(result.size() + copies, page);
    }
    return result;
}

Status printReport(const ReportDocument& document, QPrinter& printer, double pictureDpi,
                   const std::function<bool(qsizetype, qsizetype)>& progress)
{
    const QList<qsizetype> pages = pagesToPrint(printer, document.pages.size());
    if (pages.isEmpty())
        return Error{ErrorCode::InvalidArgument, "The chosen pages are not in the report."};
    QPainter painter;
    if (!painter.begin(&printer))
        return Error{ErrorCode::WriteFailed, "The printer could not be started."};
    for (qsizetype i = 0; i < pages.size(); ++i) {
        if (progress && !progress(i, pages.size())) {
            printer.abort();
            return cancelledError();
        }
        if (i > 0 && !printer.newPage())
            return Error{ErrorCode::WriteFailed, "The printer did not accept a page."};
        if (!paintPage(painter, document, pages[i], printer.logicalDpiX() / kDotsPerInch, pictureDpi))
            return pictureError({});
    }
    if (!painter.end())
        return Error{ErrorCode::WriteFailed, "The print job could not be finished."};
    return okStatus();
}

} // namespace loom::reports
