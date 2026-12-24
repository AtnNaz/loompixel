#include "ui/features/Features.h"

#include "brushes/DrawingTools.h"
#include "ui/FeatureHost.h"

namespace loom::ui {

/// The tools appear in the tool bar and the Tools menu by themselves.
void installDrawingFeature(FeatureHost& host) { registerDrawingTools(host.editor().tools()); }

} // namespace loom::ui
