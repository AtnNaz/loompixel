#include "brushes/DrawingTools.h"

#include "brushes/FloodFill.h"
#include "brushes/MotifBrush.h"
#include "brushes/PatternBrush.h"
#include "brushes/SoftBrush.h"
#include "brushes/SymmetryPencil.h"
#include "curves/ShapeTools.h"

namespace loom {

void registerDrawingTools(ToolRegistry& registry)
{
    registry.add(drawing::softBrushTool());
    registry.add(drawing::patternBrushTool());
    registry.add(drawing::motifBrushTool());
    registry.add(drawing::symmetryPencilTool());
    registry.add(drawing::fillTool());
    drawing::registerShapeTools(registry);
    drawing::registerPathTools(registry);
}

} // namespace loom
