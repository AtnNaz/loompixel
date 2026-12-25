#include "ui/features/Features.h"

namespace loom::ui {

void installFeatures(FeatureHost& host)
{
    installLayersFeature(host);
    installHistoryFeature(host);
    installOverviewFeature(host);
    installSelectionFeature(host);
    installTransformFeature(host);
    installDrawingFeature(host);
    installColorAnalysisFeature(host);
    installPaletteLibraryFeature(host);
    installColorwaysFeature(host);
    installImageProcessingFeature(host);
    installRapportFeature(host);
    installFillFeature(host);
    installMotifsFeature(host);
    installMacrosFeature(host);
    installTextileFeature(host);
    installPileFeature(host);
    installYarnFeature(host);
    installProductionFeature(host);
    installReportsFeature(host);
    installSimulationFeature(host);
    installRecoveryFeature(host);
    installPluginsFeature(host);
    installExamplesFeature(host);
    installUpdatesFeature(host);
}

} // namespace loom::ui
