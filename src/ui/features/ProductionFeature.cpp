#include "ui/FeatureHost.h"
#include "ui/features/Features.h"
#include "ui/features/ProductionPanel.h"

#include <QAction>
#include <QDockWidget>

namespace loom::ui {

void installProductionFeature(FeatureHost& host)
{
    using namespace Qt::StringLiterals;
    auto* panel = new ProductionPanel(host);
    QDockWidget* dock = host.addPanel(u"panel.production"_s, ProductionPanel::tr("Production"), panel, false, u"design"_s);
    QAction* show = host.addAction(
        MenuId::Production, u"production.show"_s, ProductionPanel::tr("&Yarn and Production Data"),
        [dock] {
            dock->show();
            dock->raise();
        },
        {}, u"production"_s, false);
    show->setStatusTip(ProductionPanel::tr("Shows the panel for construction, yarns, consumption and costs."));
    host.addAction(MenuId::Production, u"production.exportCsv"_s, ProductionPanel::tr("Export Production &CSV…"),
                   [panel] { panel->askForCsvFile(); });
}

} // namespace loom::ui
