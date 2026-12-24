#include "ui/FeatureHost.h"
#include "ui/features/Features.h"
#include "ui/features/ProductionWidgets.h"
#include "ui/features/ReportDesigner.h"
#include "ui/features/ReportPrintDialog.h"
#include "ui/features/ReportStore.h"

#include <QAction>
#include <QKeySequence>
#include <QMenu>
#include <QPointer>
#include <QWidget>

#include <functional>
#include <utility>

namespace loom::ui {

void installReportsFeature(FeatureHost& host)
{
    using namespace Qt::StringLiterals;
    auto* store = new ReportStore(host, host.window());

    // Reads the templates first if necessary, then calls `use` with the design.
    const auto withDesign = [&host, store](std::function<void(ReportSource)> use) {
        return [&host, store, use = std::move(use)] {
            commitFocusedEditor();
            const QPointer<DocumentSession> session = host.currentSession();
            if (!session)
                return;
            store->load(session, [session, use] {
                if (session)
                    use(ReportSource::of(*session));
            });
        };
    };
    const auto show = [](QDialog* dialog) {
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowModality(Qt::ApplicationModal); // no sheet on macOS: it is too large for one
        dialog->show();
    };

    QAction* design = host.addAction(MenuId::Production, u"report.designer"_s, ReportDesigner::tr("&Report Designer…"),
                                     withDesign([&host, store, show](ReportSource source) {
                                         show(new ReportDesigner(host, *store, std::move(source), host.window()));
                                     }),
                                     {}, u"report"_s);
    design->setStatusTip(ReportDesigner::tr("Arranges production reports, with a preview, printing and export."));
    host.addAction(MenuId::Production, u"report.exportExcel"_s, ReportDesigner::tr("Export &Excel Workbook…"),
                   withDesign([&host](ReportSource source) { askForReportWorkbook(host, host.window(), std::move(source)); }));

    QAction* print = host.addAction(MenuId::File, u"file.print"_s, ReportDesigner::tr("&Print…"),
                                    withDesign([&host, store, show](ReportSource source) {
                                        show(new ReportPrintDialog(host, *store, std::move(source), store->lastUsed(), host.window()));
                                    }),
                                    QKeySequence::keyBindings(QKeySequence::Print), u"print"_s);
    print->setStatusTip(ReportDesigner::tr("Prints a report about the design, with a preview."));
    QAction* pdf = host.addAction(MenuId::File, u"file.exportPdf"_s, ReportDesigner::tr("Export P&DF Report…"),
                                  withDesign([&host, store](ReportSource source) {
                                      askForReportPdf(host, host.window(), std::move(source), store->templates()[store->lastUsed()].report);
                                  }));
    pdf->setStatusTip(ReportDesigner::tr("Uses the report template that was used last."));
    // Quit stays last.
    QMenu* file = host.menu(MenuId::File);
    for (QAction* action : file->actions()) {
        if (action->objectName() == "file.quit"_L1)
            file->insertActions(action, {pdf, print, file->insertSeparator(action)});
    }
}

} // namespace loom::ui
