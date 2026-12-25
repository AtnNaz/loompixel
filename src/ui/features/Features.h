#pragma once

namespace loom::ui {

class FeatureHost;

// One function per file in this directory. installFeatures() calls them in this
// order, which is also the order of menu entries.
void installLayersFeature(FeatureHost& host);
void installHistoryFeature(FeatureHost& host);
void installOverviewFeature(FeatureHost& host);
void installSelectionFeature(FeatureHost& host);
void installTransformFeature(FeatureHost& host);
void installDrawingFeature(FeatureHost& host);
void installColorAnalysisFeature(FeatureHost& host);
void installPaletteLibraryFeature(FeatureHost& host);
void installColorwaysFeature(FeatureHost& host);
void installImageProcessingFeature(FeatureHost& host);
void installRapportFeature(FeatureHost& host);
void installFillFeature(FeatureHost& host);
void installMotifsFeature(FeatureHost& host);
void installMacrosFeature(FeatureHost& host);
void installTextileFeature(FeatureHost& host);
void installPileFeature(FeatureHost& host);
void installYarnFeature(FeatureHost& host);
void installProductionFeature(FeatureHost& host);
void installReportsFeature(FeatureHost& host);
void installSimulationFeature(FeatureHost& host);
void installRecoveryFeature(FeatureHost& host);
void installPluginsFeature(FeatureHost& host);
void installExamplesFeature(FeatureHost& host);
void installUpdatesFeature(FeatureHost& host);

void installFeatures(FeatureHost& host);

} // namespace loom::ui
