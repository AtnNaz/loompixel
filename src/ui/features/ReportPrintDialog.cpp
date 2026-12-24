#include "ui/features/ReportPrintDialog.h"

#include "reports/ReportOutput.h"
#include "ui/EngineText.h"
#include "ui/FeatureHost.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPrintDialog>
#include <QPrintPreviewWidget>
#include <QProgressDialog>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace loom::ui {
namespace {

using namespace Qt::StringLiterals;

constexpr double kPreviewDpi = 100.0;

/// What one layout run gives: the content too, so that it is counted only once.
struct LaidOut {
    reports::ReportContentPtr content;
    std::shared_ptr<const reports::ReportDocument> document;
};

} // namespace

ReportPrintDialog::ReportPrintDialog(FeatureHost& host, ReportStore& store, ReportSource source, int templateIndex, QWidget* parent)
    : QDialog(parent)
    , m_host(host)
    , m_store(store)
    , m_source(std::move(source))
    , m_screen(QPrinter::HighResolution)
    , m_printer(QPrinter::HighResolution)
    , m_template(new QComboBox)
    , m_preview(new QPrintPreviewWidget(&m_screen))
    , m_back(new QToolButton)
    , m_forward(new QToolButton)
    , m_page(new QLabel)
    , m_print(new QPushButton(tr("&Print…")))
    , m_task(this)
{
    setWindowTitle(tr("Print Report"));
    m_template->setObjectName(u"reportPrint.template"_s);
    for (const reports::StoredTemplate& stored : m_store.templates())
        m_template->addItem(stored.report.name);
    m_template->setCurrentIndex(templateIndex);
    m_print->setObjectName(u"reportPrint.print"_s);
    m_print->setEnabled(false);
    m_print->setDefault(true);
    m_page->setObjectName(u"reportPrint.page"_s);
    m_back->setArrowType(Qt::LeftArrow);
    m_back->setToolTip(tr("Previous page"));
    m_forward->setArrowType(Qt::RightArrow);
    m_forward->setToolTip(tr("Next page"));
    auto* fit = new QToolButton;
    fit->setText(tr("Whole Page"));
    auto* wide = new QToolButton;
    wide->setText(tr("Page Width"));

    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("Template:")));
    top->addWidget(m_template);
    top->addStretch();
    top->addWidget(m_back);
    top->addWidget(m_page);
    top->addWidget(m_forward);
    top->addStretch();
    top->addWidget(fit);
    top->addWidget(wide);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->addButton(m_print, QDialogButtonBox::ActionRole);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_preview, 1);
    layout->addWidget(buttons);
    resize(820, 760);

    connect(m_preview, &QPrintPreviewWidget::paintRequested, this, [this](QPrinter* printer) {
        if (!m_document)
            return;
        reports::preparePrinter(*printer, *m_document);
        if (const Status status = reports::printReport(*m_document, *printer, kPreviewDpi); !status)
            m_page->setText(engineText(status.error().message));
    });
    connect(m_preview, &QPrintPreviewWidget::previewChanged, this, [this] {
        const int count = m_document ? static_cast<int>(m_document->pages.size()) : 0;
        const int page = std::clamp(m_preview->currentPage(), 1, std::max(1, count));
        m_back->setEnabled(page > 1);
        m_forward->setEnabled(page < count);
        if (count > 0)
            m_page->setText(tr("Page %1 of %2").arg(page).arg(count));
    });
    connect(m_back, &QToolButton::clicked, this, [this] { m_preview->setCurrentPage(m_preview->currentPage() - 1); });
    connect(m_forward, &QToolButton::clicked, this, [this] { m_preview->setCurrentPage(m_preview->currentPage() + 1); });
    connect(fit, &QToolButton::clicked, m_preview, &QPrintPreviewWidget::fitInView);
    connect(wide, &QToolButton::clicked, m_preview, &QPrintPreviewWidget::fitToWidth);
    connect(m_template, &QComboBox::currentIndexChanged, this, [this](int index) {
        m_store.setLastUsed(index);
        layOut();
    });
    connect(m_print, &QPushButton::clicked, this, &ReportPrintDialog::askAndPrint);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layOut();
}

void ReportPrintDialog::layOut()
{
    m_print->setEnabled(false);
    m_page->setText(tr("Preparing…"));
    m_task.start<LaidOut>(
        [source = m_source, report = m_store.templates()[m_template->currentIndex()].report](const OperationContext& context) -> Result<LaidOut> {
            const Result<reports::ReportContentPtr> content = source.collect();
            if (!content)
                return content.error();
            Result<reports::ReportDocument> document = reports::layoutReport(report, content.value(), context);
            if (!document)
                return document.error();
            return LaidOut{content.value(), std::make_shared<const reports::ReportDocument>(std::move(document).value())};
        },
        [this](Result<LaidOut> result) {
            if (!result) {
                m_document.reset();
                m_page->setText(engineText(result.error().message));
                m_preview->updatePreview();
                return;
            }
            m_source.content = result.value().content;
            m_document = result.value().document;
            m_print->setEnabled(true);
            m_preview->updatePreview();
        });
}

void ReportPrintDialog::askAndPrint()
{
    if (!m_document)
        return;
    reports::preparePrinter(m_printer, *m_document);
    const int count = static_cast<int>(m_document->pages.size());
    QPrintDialog dialog(&m_printer, this);
    dialog.setOptions(QAbstractPrintDialog::PrintToFile | QAbstractPrintDialog::PrintPageRange
                      | QAbstractPrintDialog::PrintCollateCopies | QAbstractPrintDialog::PrintShowPageSize);
    dialog.setMinMax(1, count);
    dialog.setFromTo(1, count);
    dialog.setPrintRange(QAbstractPrintDialog::AllPages);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QSizeF chosen = m_printer.pageLayout().fullRect(QPageLayout::Millimeter).size();
    const QSizeF wanted = m_document->paper;
    if ((chosen.width() < wanted.width() - 2.0 || chosen.height() < wanted.height() - 2.0)
        && QMessageBox::question(this, tr("Print Report"),
                                 tr("The paper in the printer (%1 × %2 mm) is smaller than the page of the report (%3 × %4 mm). "
                                    "Physical sizes are kept, so parts will be cut off. Print anyway?")
                                     .arg(QString::number(std::lround(chosen.width())), QString::number(std::lround(chosen.height())),
                                          QString::number(std::lround(wanted.width())), QString::number(std::lround(wanted.height()))))
            != QMessageBox::Yes)
        return;
    printTo(m_printer);
}

void ReportPrintDialog::printTo(QPrinter& printer)
{
    if (!m_document)
        return;
    // Printer drivers want to be used from this thread. The progress dialog
    // keeps the window alive between pages.
    QProgressDialog progress(tr("Printing…"), tr("Cancel"), 0, static_cast<int>(m_document->pages.size()), this);
    progress.setWindowModality(Qt::WindowModal);
    const Status status = reports::printReport(*m_document, printer, reports::kPrintPictureDpi, [&progress](qsizetype done, qsizetype total) {
        progress.setMaximum(static_cast<int>(total));
        progress.setValue(static_cast<int>(done));
        return !progress.wasCanceled();
    });
    progress.reset();
    if (status)
        m_host.showStatus(tr("The report was sent to the printer."));
    else if (status.error().code != ErrorCode::Cancelled)
        m_host.showError(tr("The report could not be printed."), engineText(status.error().message));
}

} // namespace loom::ui
