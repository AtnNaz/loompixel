#include "ui/features/Features.h"

#include "layers/LayerOperations.h"
#include "ui/FeatureHost.h"
#include "ui/features/LayerPanel.h"

#include <QCoreApplication>

namespace loom::ui {

void installLayersFeature(FeatureHost& host)
{
    registerLayerOperations(host.operations().registry());
    auto* panel = new LayerPanel(host);
    panel->addCommands();
    host.addPanel(QStringLiteral("panel.layers"), QCoreApplication::translate("Layers", "Layers"), panel, true, QStringLiteral("design"));
}

} // namespace loom::ui
